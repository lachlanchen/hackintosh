// SPDX-License-Identifier: MIT
#include "gp106_copy_fixture.hpp"
#include "gp106_copy_model.hpp"
#include "../gpu/gp106/CopyWindow.hpp"
#include "../gpu/gp106/CopyStatus.hpp"
#include "../gpu/gp106/CopyCard.hpp"
#include "../gpu/gp106/CopyProvider.hpp"
#ifdef ORCHARD_COLD_COPY
#include "gp106_cold_fixture.hpp"
#endif
#include <atomic>
#include <thread>
#include <cstdio>

using namespace orchard::pascal;
using namespace orchard::pascal::copy;
using channel::Binding;
using fixture::bus;

namespace {
enum class Fault {
    none, reserve, generation, ticket, shortPage, wrongPage, alias, separateMapping, shadow,
    selected, bound, pending, preempt, dmaShort, ceWrong, ceAlias, fifoFault, dmaFault, mmuFault,
    ceFault, engineFault, engineBusy, foreignChannel, dmaSwitch, dirtyRam, dirtyList, dirtyUser,
    wrongLane, revoked, error, clock, expire, changeBinding, statusLoss,
    beforePut, unbound, activePreempt, activePending, deadPreempt, deadRunlist, disabled,
    stale, moved, timeout, corruptRam, corruptList, corruptTail, neverIdle, neverFetched,
    rewind, overshoot, put, pause, lateFault, lateDma, lateCopy, lateSwitch, losePower, leaveBusy,
    clear, release, count
};
struct alignas(page) Page { uint32_t words[page/4]; };
constexpr uint32_t guard=0x5a5a5a5a;

// Three physical pages. The host aperture reuses the same addresses as
// the window changes. Any write outside the selected extent is an error.
struct Board final : copy::Device {
    Fixture &f;
    Fault fault;
    Readbacks &readback;
    Binding id{};
    Placement p{};
    Page global{},slot{},selector{},port[3]{},store[3]{},dma{},ce{},cache{};
    unsigned alias[3]{},offsets[3]{},selected=0,observations=0,changes=0,progress=0,pauses=0;
    unsigned interrupt=0,online=0;
    unsigned disconnect=0;
    mutable unsigned checks=0;
    uint64_t now=17,addresses[3]{};
    bool opened=false,isolated=false,released=false,reset=false,transferred=false,injected=false;
    int moveAtPut=-1;
    bool strayWrite=false,extraView=false;

    Board(Fixture &f,Fault fault,Readbacks &r):f(f),fault(fault),readback(r) {}
    uint64_t nowUs() const override { return now; }
    bool host() const { return id.target==channel::Target::coherent; }
    uint32_t *userWords() {
        return host() ? reinterpret_cast<uint32_t *>(bus.controls.bytes+page) :
                        port[alias[2]].words+id.userd%page/4;
    }

    void flush() {
        if (host()) {
            assert(!selected && !changes && !selector.words[0x700/4]);
            if (bus.controls.bytes) {
                const auto raw=bus.controls.deviceBytes();
                std::memcpy(store[0].words,raw,page);
                std::memcpy(store[1].words,raw+2*page,page);
                std::memcpy(store[2].words,raw+page,page);
            }
            return;
        }
        for (unsigned i=0;i<3;++i) {
            if (alias[i]!=i) continue;
            bool mapped=false;
            for (unsigned n=0;n<3;++n) {
                if (alias[n]!=i || addresses[n]/0x100000*16!=selected) continue;
                assert(!mapped);
                mapped=true;
                store[n]=port[i];
            }
            if (!mapped) for (auto word:port[i].words) assert(word==guard);
        }
        const unsigned base=id.userd%page/4;
        for (unsigned i=0;i<page/4;++i)
            if (i<base || i>=base+128) assert(store[2].words[i]==guard);
    }
    void select() {
        const auto value=selector.words[0x700/4];
        if (value==selected) return;
        assert(!(value&15) && !slot.words[id.channel%512*2]);
        selected=value;
        ++changes;
        for (auto &view:port) for (auto &word:view.words) word=guard;
        for (unsigned n=0;n<3;++n)
            if (addresses[n]/0x100000*16==selected) port[alias[n]]=store[n];
    }
    bool reserve(const Binding &b,const Placement &plan,Views &v) override {
        assert(!opened && !released && !isolated && f.dma.discard()==kIOReturnBusy);
        opened=true;
        id=b;
        p=plan;
        assert(p.lane.instance==2 && p.lane.list==3);
        if (host()) {
            const auto &c=bus.controls;
            assert(c.bytes && !c.buffered && !id.channel && !id.group && !id.runQueue);
            assert(id.instance==c.first && id.userd==c.first+8192 && p.runlist==c.first+16384);
            assert(p.system.instance==id.instance && p.system.userd==id.userd && p.system.list==p.runlist);
            assert(!p.slots.vramBytes && !p.slots.instanceVram && !p.slots.userdPoolVram);
        } else {
            assert(id.instance==f.grant.extent.offset && id.userd==id.instance+4096+id.channel*512);
            assert(p.runlist==id.instance+0x201000 && !p.system.any());
        }
        addresses[0]=b.instance;
        addresses[1]=p.runlist;
        addresses[2]=b.userd/4096*4096;
        for (unsigned i=0;i<3;++i) {
            offsets[i]=0x700000+addresses[i]%0x100000;
            alias[i]=i;
            for (unsigned j=0;j<i;++j) if (offsets[j]==offsets[i]) alias[i]=alias[j];
            for (auto &word:port[i].words) word=guard;
        }
        auto data=[&](unsigned i) { return channel::FifoPage{port[alias[i]].words,offsets[i],page}; };
        v={{selector.words,0x1000,page},data(0),data(1),data(2),
           {{global.words,0x2000,page},{slot.words,0x800000u+b.channel/512*4096,page},f.epoch,f.ticket},
           {dma.words,0x3000,page},{ce.words,0x104000,page},{cache.words,0x70000,page}};
        assert(p.lane.engine==1 && p.lane.pbdma==3);
        if (host()) {
            v.selector=v.instance=v.list=v.userd={};
            if (extraView) v.selector={selector.words,0x1000,page};
            return true;
        }
        for (auto &x:store[2].words) x=guard;
        auto *user=store[2].words+b.userd%page/4;
        std::memset(user,0,512);
        switch (fault) {
        case Fault::reserve: return false;
        case Fault::generation: --v.fifo.generation; break;
        case Fault::ticket: --v.fifo.ticket; break;
        case Fault::shortPage: --v.userd.length; break;
        case Fault::wrongPage: v.list.barOffset^=4096; break;
        case Fault::alias: v.instance.words=v.fifo.slot.words; break;
        case Fault::separateMapping:
            assert(alias[2]!=2);
            v.userd.words=port[2].words;
            break;
        case Fault::shadow: v.instance.words=reinterpret_cast<uint32_t *>(readback.instance); break;
        case Fault::selected: selector.words[0x700/4]=0x2000000; break;
        case Fault::bound: slot.words[id.channel%512*2]=1; break;
        case Fault::pending: global.words[(0x284+3*8)/4]=0x100000; break;
        case Fault::preempt: global.words[0x634/4]=0x100000; break;
        case Fault::dmaShort: --v.dmaStatus.length; break;
        case Fault::ceWrong: v.copyStatus.barOffset+=page; break;
        case Fault::ceAlias: v.copyStatus.words=v.dmaStatus.words; break;
        case Fault::fifoFault: global.words[0x100/4]=1; break;
        case Fault::mmuFault: global.words[0x59c/4]=2; break;
        case Fault::dmaFault: global.words[0x5a0/4]=8; break;
        case Fault::ceFault: ce.words[0x510/4]=4; break;
        case Fault::engineFault: global.words[0x648/4]=0x40000000; break;
        case Fault::engineBusy: global.words[0x648/4]=0x80002000|id.channel; break;
        case Fault::foreignChannel: global.words[0x648/4]=0x2000|(id.channel^1); break;
        case Fault::dmaSwitch: dma.words[0x8c/4]=0x8000; break;
        case Fault::dirtyRam: store[0].words[1023]=8; break;
        case Fault::dirtyList: store[1].words[456]=23; break;
        case Fault::dirtyUser: user[127]=42; break;
        default: break;
        }
        return true;
    }
    bool current(const Binding &b,const Views &v) const override {
        if (observations==4 && (fault==Fault::changeBinding || fault==Fault::statusLoss)) {
            ++checks;
            if (fault==Fault::statusLoss && checks==disconnect) {
                ++f.ready;
                return false;
            }
            // Each value alone is admissible with zero status words.
            // A binding change between observations is not.
            if (fault==Fault::changeBinding && checks==6)
                v.fifo.slot.words[id.channel%512*2]^=id.bindWord();
        }
        return b==id && opened && !released && !isolated &&
               v.selector.words==(host()?nullptr:selector.words);
    }

    void execute(Observation &o) {
        auto *user=userWords();
        const auto target=host()?0x20000000u:0;
        assert(viewsUserSelected() && slot.words[id.channel%512*2]==(0x80000000u|target|uint32_t(id.instance>>12)));
        assert(global.words[0x270/4]==(target|p.runlist/4096) && global.words[0x274/4]==0x300002);
        assert(store[1].words[2]==id.channel && store[1].words[3]==(host()?0:id.instance/4096));
        const auto ram=reinterpret_cast<uint8_t *>(store[0].words);
        assert(model::read(ram+8)==(id.userd|(host()?2:0)) && model::read(ram+0x200)==(id.root|0xc06));
        ++progress;
        auto &get=user[0x88/4], &put=user[0x8c/4];
        if (fault==Fault::put) { put=1; return; }
        if (fault==Fault::overshoot) { get=3; return; }
        if (fault==Fault::neverFetched) return;
        if (fault==Fault::neverIdle) { get=2; o.idle=false; return; }
        // The owner says idle while the status words show DMA, then engine
        // activity. GET reaches 2 before the copy is complete.
        dma.words[0x8c/4]=progress==1 ? 0x2000|id.channel : 0;
        global.words[0x648/4]=progress==2 ? 0x80003000|id.group : 0;
        if (progress==1) { get=1; return; }
        if (fault==Fault::rewind) { get=0; return; }
        get=2;
        if (progress==2) return;
        if (!transferred) {
            auto &d=*reinterpret_cast<Data *>(bus.deviceBytes());
            model::transfer(id.tag,d,host());
            std::memcpy(d.block[fence]+releaseOffset,&id.tag,4);
            if (strayWrite) bus.controls.bytes[2*page-1]=0x1f;
            transferred=true;
            if (fault==Fault::losePower) ++f.epoch;
        } else if (progress==4) {
            if (fault==Fault::leaveBusy) o.idle=false;
            if (fault==Fault::lateFault) o.faultFree=false;
            if (fault==Fault::lateCopy) ce.words[0x510/4]=4;
            if (fault==Fault::lateDma) dma.words[0x8c/4]=0x2000|id.channel;
            if (fault==Fault::lateSwitch) global.words[0x648/4]=0xa000|id.channel;
        }
    }
    bool viewsUserSelected() const { return host() || id.userd/0x100000*16==selected; }
    bool observe(const Binding &b,const Views &v,Observation &o) override {
        assert(current(b,v) && f.dma.discard()==kIOReturnBusy);
        fixture::drainChannel(slot.words[id.channel%512*2+1]);
        flush();
        select();
        ++observations;
        o={p.generation,p.ticket,p.ordinal+observations,p.lane,true,true,true};
        if (interrupt==observations) { ++f.ready; return true; }
        if (observations==4) switch (fault) {
        case Fault::wrongLane: ++o.lane.pbdma; break;
        case Fault::revoked: o.exclusive=false; break;
        case Fault::error: o.faultFree=false; break;
        case Fault::clock: --now; break;
        case Fault::expire: now+=channel::Runlist::budgetUs; break;
        case Fault::stale: --o.ordinal; break;
        case Fault::moved: selector.words[0x700/4]^=16; break;
        case Fault::timeout: return false;
        default: break;
        }
        if (!injected && store[1].words[0] && !transferred) {
            if (fault==Fault::corruptRam) store[0].words[1000]=4;
            if (fault==Fault::corruptList) port[alias[1]].words[0]^=1;
            if (fault==Fault::corruptTail) port[alias[1]].words[1023]=1;
            injected=true;
        }
        if (viewsUserSelected()) {
            auto user=userWords();
            if (!user[0x8c/4] && global.words[0x274/4]==0x300002 && ++online==2) {
                if (moveAtPut>=0) {
                    assert(host());
                    if (moveAtPut<3) bus.controls.movePage=moveAtPut;
                    else bus.movePage=moveAtPut-3;
                }
                if (fault==Fault::beforePut) o.idle=false;
                if (fault==Fault::unbound) slot.words[id.channel%512*2]=0;
                if (fault==Fault::activePreempt) global.words[0x634/4]=0x100000;
                if (fault==Fault::activePending) global.words[(0x284+3*8)/4]=0x100000;
                if (fault==Fault::deadPreempt) global.words[0x634/4]=0xdead0000;
                if (fault==Fault::deadRunlist) global.words[(0x284+3*8)/4]=0xdeadffff;
                if (fault==Fault::disabled) slot.words[id.channel%512*2+1]=0;
            }
            if (user[0x8c/4]==2 && global.words[0x274/4]==0x300002 &&
                slot.words[id.channel%512*2+1]==1) execute(o);
            if (fault==Fault::clear && transferred && !user[0x8c/4]) user[123]=15;
        }
        return true;
    }
    bool barrier(const Binding &b,const Views &v,Barrier,SubmissionWindow w) override {
        return current(b,v) && w.open(now);
    }
    bool pause(SubmissionWindow w) override {
        ++pauses;
        return fault!=Fault::pause && w.open(++now);
    }
    bool release(const Binding &b) override {
        assert(b==id && transferred && !selected && !selector.words[0x700/4] && !released && !isolated);
        assert(!slot.words[id.channel%512*2] && global.words[0x274/4]==0x300000);
        flush();
        for (unsigned i=0;i<page/4;++i) assert(!store[0].words[i] && !store[1].words[i]);
        const auto user=store[2].words+id.userd%page/4;
        for (unsigned i=0;i<128;++i) assert(!user[i]);
        released=fault!=Fault::release;
        return released;
    }
    void isolate(const Binding &b) override {
        assert(b==id && !released && !isolated);
        isolated=true;
    }
    bool resetConfirmed(const Binding &b) const override { return b==id && isolated && reset; }
};

#include "gp106_copy_card.inc"
#include "gp106_copy_session.inc"
#include "gp106_copy_provider.inc"
#include "gp106_copy_dispatch.inc"

static void hostGuard() {
    for (bool buffered:{false,true}) for (int fault=0;fault<18;++fault) {
        Fixture f(buffered);
        alignas(page) Readbacks copies{};
        Board b(f,Fault::none,copies);
        assert(!f.prepareSystem() && !f.cleanup);
        auto &c=bus.controls;
        if (fault<12) b.moveAtPut=fault;
        else if (fault<15) c.bytes[(fault-11)*page-1]=1;
        else if (fault==15) b.extraView=true;
        else if (fault==16) b.strayWrite=true;
        else c.bytes[page+channel::userdBytes]=1;
        Window window(f.dma,f.hold,b,copies);
        assert(window.run()==Outcome::isolated && b.isolated && !b.changes && !b.released);
        assert(b.transferred==(fault==16) && !window.releaseAfterReset());
        if (fault<12) assert(b.online==2 && !b.progress && !b.userWords()[channel::gpPut/4]);
        if (fault==16) assert(c.bytes[2*page-1]==0x1f);
        assert(f.dma.discard()==kIOReturnBusy && bus.bytes && c.bytes && !bus.detaches && !c.detaches);
        b.reset=true;
        assert(window.releaseAfterReset() && !window.releaseAfterReset());
        f.released();
    }
    std::puts("GP106 host guard: 24 remaps before PUT and 12 aperture or padding faults. Simulated only.");
}

unsigned check(Fault fault,unsigned channelId,uint64_t base,bool buffered,unsigned interrupt=0,
               unsigned disconnect=1) {
    Fixture f(buffered);
    f.grant.extent.offset=base;
    f.grant.channel=channelId;
    alignas(page) Readbacks copies{};
    Board board(f,fault,copies);
    board.interrupt=interrupt;
    board.disconnect=disconnect;
    assert(f.prepare()==kIOReturnSuccess);
    Window window(f.dma,f.hold,board,copies);
    const bool good=fault==Fault::none && !interrupt;
    const auto result=window.run();
    if (result!=(good?Outcome::copied:Outcome::isolated))
        std::fprintf(stderr,"Window: fault %u, interruption %u, channel %u, result %d, observation %u\n",
                     unsigned(fault),interrupt,channelId,int(result),board.observations);
    assert(result==(good?Outcome::copied:Outcome::isolated));
    assert(window.run()==Outcome::refused && !window.releaseAfterReset());
    if (good) {
        assert(board.released && !board.isolated && board.pauses==2 && board.changes>=6);
        for (unsigned i=0;i<page;++i) assert(!copies.list[i] && !copies.instance[i]);
    } else {
        assert(board.isolated && !board.released && f.dma.discard()==kIOReturnBusy && !bus.detaches);
        if (fault==Fault::changeBinding || fault==Fault::statusLoss) {
            assert(board.observations==4 && !board.transferred && !board.progress);
            assert(board.checks==(fault==Fault::changeBinding ? 9 : disconnect));
        }
        if (fault>=Fault::reserve && fault<=Fault::dirtyUser) {
            assert(!board.store[0].words[4] && !board.store[1].words[0]);
            assert(!board.slot.words[channelId%512*2+1] && !board.transferred);
        }
        if (fault==Fault::neverIdle || fault==Fault::neverFetched) {
            assert(!board.transferred && board.pauses==channel::Runlist::maxWaits);
        }
        if (fault>=Fault::beforePut && fault<=Fault::disabled) {
            assert(board.online==2 && !board.progress);
            assert(!board.port[board.alias[2]].words[board.id.userd%page/4+0x8c/4]);
        }
        board.reset=true;
        assert(window.releaseAfterReset() && !window.releaseAfterReset());
    }
    f.released();
    return board.observations;
}
}

#ifdef ORCHARD_COLD_COPY
void coldDispatchTests() { dispatchTests(); }
#endif
void copyWindowTests() {
    cardTests();
    sessionTests();
    providerTests();
    dispatchTests();
    hostGuard();
    constexpr uint32_t bound=0x80000400;
    status::Sample s{0,0,0,0,0,0,bound};
    for (uint32_t id=0;id<4096;++id) {
        const uint32_t group=4095-id;
        s.engineState=0x2000|id;
        assert(status::inspect(s,id,group,bound)==status::Result::idle);
        assert(status::inspect(s,id^1,group,bound)==status::Result::reject);
        s.engineState=0x80003000|group;
        assert(status::inspect(s,id,group,bound)==status::Result::busy);
        assert(status::inspect(s,id,group^1,bound)==status::Result::reject);
        s.engineState=0;
        s.dmaState=0x3000|group;
        assert(status::inspect(s,id,group,bound)==status::Result::busy);
        assert(status::inspect(s,id,group^1,bound)==status::Result::reject);
        s.dmaState=0;
    }
    for (unsigned i=0;i<32;++i) {
        s.engineState=1u<<i;
        assert(status::inspect(s,1,2,bound)==status::Result::reject);
        s.engineState=0;
        s.dmaState=1u<<i;
        assert(status::inspect(s,1,2,bound)==status::Result::reject);
        s.dmaState=0;
    }
    unsigned transfers=0,failures=0,interruptions=0;
    for (bool buffered:{false,true}) {
        for (auto base:{0x400000ull,0x4ff000ull,0x100100000ull,0x1400ff000ull}) {
            for (unsigned id:{0,7,8,12,511,512,2039,2040,2047,2048,4095}) {
                check(Fault::none,id,base,buffered);
                ++transfers;
            }
        }
        for (unsigned i=1;i<unsigned(Fault::count);++i) {
            check(static_cast<Fault>(i),0,0x400000,buffered);
            ++failures;
        }
        for (unsigned n=2;n<=9;++n) {
            check(Fault::statusLoss,4095,0x100100000,buffered,0,n);
            ++failures;
        }
        const auto count=check(Fault::none,4095,0x100100000,buffered);
        ++transfers;
        for (unsigned n=1;n<=count;++n) {
            assert(check(Fault::none,4095,0x100100000,buffered,n)==n);
            ++interruptions;
        }
    }
    std::printf("GP106 copy window: %u transfers, %u faults, %u interruptions. Simulated apertures only.\n",
                transfers,failures,interruptions);
}
