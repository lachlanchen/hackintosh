// SPDX-License-Identifier: MIT
#include "gp106_copy_fixture.hpp"
#include "gp106_copy_model.hpp"
#include "../gpu/gp106/CopyQueue.hpp"
#include "../gpu/gp106/FifoPort.hpp"
#include <cstdio>

using namespace orchard::pascal;
using namespace orchard::pascal::copy;
using channel::Binding;
using channel::FifoViews;
using channel::UserdBlock;
using fixture::bus;

namespace {
enum class Fault {
    none, stage, stageTimeout, instance, offset, stale, acquire, alias, ticket, userd, routing,
    ordinal, listGap, listBytes, listId, missing, corruptDma, waitForever, drain, clock, expire,
    put, get, lost, stop, retire, release, tagOnly, rowsOnly, otherPage, moved, sync, count
};
struct Board final : Owner, channel::FifoOwner {
    Fixture &f;
    Fault fault;
    Binding bound{};
    unsigned checks=0, loseAt=0, samples=0;
    uint64_t now=14;
    bool staged=false, released=false, isolated=false, reset=false, seen=false;
    alignas(page) uint32_t global[page/4]{},slot[page/4]{},user[page/4]{};
    uint8_t ram[page]{},list[page]{};
    explicit Board(Fixture &fixture,Fault fault):f(fixture),fault(fault) {}
    uint64_t nowUs() const override { return now; }

    bool stage(const Binding &id,const Placement &p,Controls c,SubmissionWindow w,InstanceReadback &out) override {
        assert(!staged && f.dma.discard()==kIOReturnBusy && w.open(now));
        staged=true;
        bound=id;
        assert(id.root==bus.first+2*root*page && id.fifo==bus.first+2*ring*page);
        assert(id.instance==0x400000 && id.userd==0x402800 && id.generation==p.generation);
        assert(p.lane.list==3 && p.lane.engine==1 && p.lane.pbdma==3 && p.lane.instance==2);
        std::memcpy(ram,c.instance,sizeof(ram));
        std::memcpy(user,c.userd,sizeof(c.userd));
        std::memcpy(list,c.runlist,sizeof(c.runlist));
        assert(model::read(ram+0x200)==(id.root|0xc06) && model::read(ram+8)==id.userd);
        out={f.epoch,f.ticket,id.instance,ram,sizeof(ram)};
        if (fault==Fault::stageTimeout) now+=channel::Runlist::budgetUs;
        if (fault==Fault::instance) ram[0x201]^=1;
        if (fault==Fault::offset) out.offset+=page;
        if (fault==Fault::stale) --out.generation;
        if (fault==Fault::alias) out.bytes=c.instance;
        if (fault==Fault::userd) user[channel::userdBytes/4-1]=8;
        if (fault==Fault::listBytes) list[12]^=1;
        if (fault==Fault::listGap) list[page-1]=2;
        if (fault==Fault::corruptDma) bus.deviceBytes()[page*ring+2048]^=1;
        return fault!=Fault::stage;
    }
    bool acquire(const Binding &id,UserdBlock &out) override {
        assert(id==bound && staged);
        out={user,channel::userdBytes,id.userd,id.generation,f.ticket};
        if (fault==Fault::ticket) ++out.ticket;
        return fault!=Fault::acquire;
    }
    bool current(const Binding &id,const UserdBlock &b) const override {
        return id==bound && b.words==user && !released && !isolated;
    }
    bool inspect(const Binding &id,FifoViews &views,channel::ScheduleReadback &out) override {
        assert(bound==id);
        views={{global,0x2000,page},{slot,0x800000,page},f.epoch,f.ticket};
        channel::RunlistReading a{f.epoch,f.ticket,58,0x601000,3,1,true,true};
        if (fault==Fault::ordinal) --a.ordinal;
        if (fault==Fault::routing) a.queues=3;
        if (fault==Fault::listId) ++a.id;
        out={a,a,list,page};
        ++out.after.ordinal;
        return fault!=Fault::missing;
    }
    bool current(const Binding &id,const FifoViews &v) const override {
        return bound==id && v.global.words==global && v.slot.words==slot && !isolated && !released;
    }
    bool drain(const Binding &id,const FifoViews &v,bool &idle) override {
        assert(current(id,v) && f.dma.discard()==kIOReturnBusy);
        fixture::drainChannel(slot[id.channel*2+1]);
        ++samples;
        if (++checks==loseAt) ++f.ready;
        if (samples==4 && fault==Fault::waitForever) global[(0x284+3*8)/4]=1<<20;
        if (samples==3 && fault==Fault::clock) now=13;
        if (samples==9 && fault==Fault::retire) idle=false;
        else idle=true;
        return !(samples==5 && fault==Fault::stop);
    }
    bool pause(SubmissionWindow w) override { ++now; return w.open(now); }

    bool beforePut(const Binding &id,const UserdBlock &b,SubmissionWindow w) override {
        return samples==4 && current(id,b) && w.open(now);
    }
    bool awaitIdle(const Binding &id,const route::Lane &lane,SubmissionWindow w) override {
        assert(staged && !seen && id==bound && lane.list==3 && w.open(now));
        seen=true;
        assert(user[channel::gpGet/4]==0 && user[channel::gpPut/4]==2);
        assert(slot[id.channel*2]==(0x80000000u|0x400) && slot[id.channel*2+1]==1);
        assert(global[0x270/4]==0x601 && global[0x274/4]==0x300002);
        auto &data=*reinterpret_cast<Data *>(bus.deviceBytes());
        if (fault!=Fault::tagOnly) model::transfer(id.tag,data);
        if (fault!=Fault::rowsOnly) std::memcpy(data.block[fence]+releaseOffset,&id.tag,4);
        if (fault==Fault::otherPage) data.block[small][page-1]^=1;
        if (fault==Fault::moved) bus.shiftSegment=root;
        if (fault==Fault::sync) bus.failRead=bus.reads+1;
        if (fault==Fault::lost) ++f.ready;
        if (fault==Fault::put) user[channel::gpPut/4]=1;
        user[channel::gpGet/4]=fault==Fault::get ? 1 : 2;
        if (fault==Fault::expire) now+=w.duration;
        return true;
    }
    bool drainDeviceWrites(const Binding &id,const UserdBlock &b) override {
        return current(id,b) && seen && fault!=Fault::drain;
    }
    bool revoke(const Binding &id) override {
        assert(id==bound && seen && samples==9 && !released);
        assert(!slot[id.channel*2] && !slot[id.channel*2+1]);
        assert(global[0x274/4]==0x300000 && global[0x634/4]==(0x1000000|id.group));
        released=fault!=Fault::release;
        return released;
    }
    void isolate(const Binding &id) override {
        assert(id==bound && !isolated && !released);
        isolated=true;
    }
    bool resetConfirmed(const Binding &id) const override { return isolated && reset && id==bound; }
};

void check(Fault fault,bool buffered,unsigned interrupted=0) {
    Fixture f(buffered);
    f.tag+=static_cast<unsigned>(fault)*77;
    assert(!f.prepare());
    Board board(f,fault);
    board.loseAt=interrupted;
    channel::FifoPort fifo(board);
    Queue q(f.dma,f.hold,board,fifo);
    const auto expected=interrupted ? Outcome::isolated : fault==Fault::none ?
        Outcome::copied : fault>=Fault::tagOnly ? Outcome::mismatch : Outcome::isolated;
    assert(q.run()==expected && q.run()==Outcome::refused);
    Queue second(f.dma,f.hold,board,fifo);
    assert(second.run()==Outcome::refused && !second.releaseAfterReset());
    assert(!q.releaseAfterReset());
    if (expected==Outcome::isolated) {
        assert(board.isolated && !board.released && !bus.detaches && f.dma.discard()==kIOReturnBusy);
        board.reset=true;
        assert(q.releaseAfterReset() && !q.releaseAfterReset());
    } else {
        assert(board.released && !board.isolated && board.seen && bus.reads==4);
    }
    f.released();
}
}

void copyQueueTests() {
    for (bool buffered:{false,true}) {
        for (unsigned i=0;i<unsigned(Fault::count);++i) check(static_cast<Fault>(i),buffered);
        for (unsigned i=1;i<=9;++i) check(Fault::none,buffered,i);
    }
    std::printf("GP106 copy queue: 2 whole transfers, %u faults and 18 ownership losses. RAM only.\n",
                2*(unsigned(Fault::count)-1));
}
