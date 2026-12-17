// SPDX-License-Identifier: MIT
// Host-side USERD and FIFO model shared by both channel lifetimes.
static unsigned scheduleRuns=0,sequences=0,driven=0;

struct Port final : channel::QueuePort {
    const gr::Input &in;
    alignas(512) uint32_t words[128]{};
    uint8_t *userd=reinterpret_cast<uint8_t *>(words);
    uint32_t get() const { return OSReadLittleInt32(userd,0x88); }
    uint32_t put() const { return OSReadLittleInt32(userd,0x8c); }
    void setGet(uint32_t index) { put32(userd+0x88,index); }
    void setPut(uint32_t index) { put32(userd+0x8c,index); }
    bool torn=false;
    mutable bool sawGet=false;
    unsigned sent=0,stops=0,holds=0;
    bool bound=false,badBind=false,badStop=false,badPublish=false,badRead=false,reset=false;
    mutable uint64_t time=0;
    mutable unsigned stallAtRead=0;
    uint64_t publishDelay=0;
    explicit Port(const gr::Input &input) : in(input) {}
    uint64_t monotonicUs() const override { return time; }
    void check(const channel::Binding &b) const {
        const auto &s=in.slots;
        assert(b.generation==in.generation && b.root==in.maps.training[vm::root]);
        assert(b.instance==s.instanceVram && b.userd==s.userdPoolVram+512*s.channel);
        assert(b.fifo==in.maps.fifoIOVA && b.tag==in.tag && b.runQueue==s.runQueue);
        assert(b.channel==s.channel && b.group==s.group);
        assert(bus.bytes && bus.fifo.bytes);
    }
    bool bind(const channel::Binding &b) override {
        check(b);
        assert(!bound);
        bound=true;
        return !badBind;
    }
    bool readCursor(const channel::Binding &b,unsigned offset,uint32_t &word) const override {
        check(b);
        assert(bound && (offset==0x88 || offset==0x8c));
        if (stallAtRead && !--stallAtRead) time+=TrainingRun::stepUs;
        word=OSReadLittleInt32(userd,offset);
        if (torn && sawGet && offset==0x8c) ++word;
        sawGet=offset==0x88;
        return !badRead;
    }
    bool publish(const channel::Binding &b,unsigned offset,uint32_t before,uint32_t after,
                 SubmissionWindow window) override {
        check(b);
        assert(bound && offset==0x8c && get()==before && put()==before && sent<steps);
        assert(before==(sent ? sent+1 : 0) && after==sent+2);
        assert(!OSReadLittleInt32(bus.deviceBytes(),completion+rowStride*sent));
        time+=publishDelay;
        if (!window.open(time)) return false;
        put32(userd+offset,after);
        ++sent;
        return !badPublish;
    }
    void fetch() {
        assert(bound && get()<put());
        auto ring=bus.fifo.deviceBytes();
        for (unsigned index=get();index<put();++index) {
            const unsigned offset=index*8;
            FifoEntry entry{};
            if (!index) {
                const uint64_t va=channel::fifoVA+channel::bindOffset;
                entry={static_cast<uint32_t>(va),static_cast<uint32_t>((va>>32)|(2<<10))};
                assert(OSReadLittleInt32(ring,channel::bindOffset)==method(0,1));
                assert(OSReadLittleInt32(ring,channel::bindOffset+4)==0xc1c0);
            } else assert(fifoEntry(vm::arena,index-1,entry));
            assert(OSReadLittleInt32(ring,offset)==entry.lo && OSReadLittleInt32(ring,offset+4)==entry.hi);
            setGet(index+1);
        }
    }
    bool stopAndInvalidate(const channel::Binding &b) override {
        check(b);
        assert(bound && ++stops==1);
        if (badStop) return false;
        bound=false;
        return true;
    }
    void quarantine(const channel::Binding &b) override {
        check(b);
        assert(++holds==1);
    }
    bool independentlyReset(const channel::Binding &b) const override {
        check(b);
        return holds && reset;
    }
    void reply(unsigned index) {
        assert(bound && sent==index+1);
        auto *device=bus.deviceBytes();
        for (unsigned i=0;i<32;++i) {
            float w,y;
            std::memcpy(&w,device+weights+4*i,4);
            std::memcpy(&y,device+labels+4*i,4);
            w=std::fma(y-w,0.25f,w);
            std::memcpy(device+weights+4*i,&w,4);
        }
        put32(device+completion+index*rowStride,in.tag+index+1);
        if (bus.buffered) assert(!OSReadLittleInt32(bus.bytes,completion+index*rowStride));
        time+=100;
    }
};

using channel::Binding;
using channel::UserdBlock;
enum class UserdFault {
    none, acquire, missing, shifted, size, vram, generation, noTicket, dirtyGet, dirtyPut,
    drain, changedGet, changedPut, revoked, late, lateAfter, lostAfter, ambiguousStop
};

struct Schedule {
    QueueBacking &queue;
    const frame::Arena &arena;
    frame::Grant grant;
    const channel::Image &base;
    const gr::Overlay &layout;
    const uint8_t *workspace;
    size_t length;
    channel::Runlist list{queue,arena,grant};
    channel::ChannelReading sample{};
    uint32_t words[7*4]{};
    unsigned count=0;

    void prepare(const gr::Input &in) {
        gr::Reservation slot{};
        assert(arena.runlist(grant,in,slot) && slot.bytes==page);
        uint8_t snapshot[page]{};
        std::memcpy(snapshot,base.runlist,sizeof(base.runlist));
        const unsigned route=scheduleRuns%channel::fifo::lists;
        channel::RunlistReading first{grant.generation,grant.ticket,in.routing->image.ordinal+1,
                                      slot.offset,route,3,true,true};
        auto second=first;
        ++second.ordinal;
        channel::RunlistCommand command{};
        assert(list.encode(in,base,layout,workspace,length,first,second,snapshot,page,command));
        assert(command.baseWord*uint64_t(page)==slot.offset && command.idCount==((route<<20)|2));
        sample={grant.generation,grant.ticket,second.ordinal+1,11,grant.channel,grant.group,route,
                0,0,0,true,true,true,true};
#ifdef ORCHARD_GR_ORACLE
        uint32_t expected[2]{};
        reference_runlist(slot.offset,route,expected);
        assert(command.baseWord==expected[0] && command.idCount==expected[1]);
        reference_fifo(slot.offset,route,in.slots.instanceVram,grant.group,grant.channel,words);
#endif
        channel::Runlist duplicate(queue,arena,grant);
        assert(!duplicate.encode(in,base,layout,workspace,length,first,second,snapshot,page,command));
    }

    void expect(const gr::Input &in,Action action,bool closing) {
        const auto result=list.advance(in,sample,closing);
        ++sample.ordinal;
        ++sample.nowUs;
        assert(result.action==action);
        if (action==Action::online || action==Action::wait || action==Action::released) {
            assert(!result.offset && !result.mask && !result.data && !result.tail);
            return;
        }
        assert(result.offset && count<7);
#ifdef ORCHARD_GR_ORACLE
        const uint32_t *w=words+4*count;
        assert(w[0]==result.offset && w[1]==result.mask && w[2]==result.data && w[3]==result.tail);
#endif
        if (action==Action::bind || action==Action::unbind)
            sample.instance=result.data;
        ++count;
    }

    void bind(const gr::Input &in) {
        prepare(in);
        expect(in,Action::bind,false);
        expect(in,Action::start,false);
        expect(in,Action::insert,false);
        sample.schedule=1<<20;
        expect(in,Action::wait,false);
        sample.schedule=0;
        expect(in,Action::online,false);
        ++scheduleRuns;
    }

    void retire(const gr::Input &in) {
        sample.nowUs+=channel::Runlist::budgetUs;
        sample.enginesIdle=false;
        expect(in,Action::stop,true);
        expect(in,Action::preempt,true);
        sample.preemption=1<<20;
        expect(in,Action::wait,true);
        sample.preemption=0;
        expect(in,Action::remove,true);
        sample.schedule=1<<20;
        expect(in,Action::wait,true);
        sample.schedule=0;
        sample.enginesIdle=true;
        expect(in,Action::unbind,true);
        expect(in,Action::released,true);
        assert(count==7 && list.advance(in,sample,true).action==Action::refused);
        ++sequences;
    }
};

// The owner can change state, but it never advances the production PUT.
struct Engine final : channel::EngineOwner {
    Port &sim;
    UserdFault fault;
    Binding captured{};
    Schedule *schedule=nullptr;
    unsigned drains=0;
    explicit Engine(Port &p,UserdFault f=UserdFault::none):sim(p),fault(f) {}
    uint64_t nowUs() const override { return sim.time; }
    bool acquire(const Binding &id,UserdBlock &block) override {
        if (schedule) schedule->bind(sim.in);
        assert(sim.bind(id));
        captured=id;
        block={sim.words,sizeof(sim.words),id.userd,id.generation,7};
        switch (fault) {
        case UserdFault::acquire: return false;
        case UserdFault::missing: block.words=nullptr; break;
        case UserdFault::shifted: ++block.words; break;
        case UserdFault::size: ++block.length; break;
        case UserdFault::vram: block.vram+=512; break;
        case UserdFault::generation: --block.generation; break;
        case UserdFault::noTicket: block.ticket=0; break;
        case UserdFault::dirtyGet: sim.setGet(1); break;
        case UserdFault::dirtyPut: sim.setPut(1); break;
        default: break;
        }
        return true;
    }
    bool current(const Binding &id,const UserdBlock &b) const override {
        sim.check(id);
        assert(sim.bound && b.words==sim.words && b.length==512 && b.vram==id.userd &&
               b.ticket==7 && b.generation==id.generation);
        if (fault==UserdFault::revoked && drains) return false;
        if (fault==UserdFault::lateAfter && sim.put()) sim.time=TrainingRun::stepUs;
        return !sim.put() || (fault!=UserdFault::lostAfter && fault!=UserdFault::ambiguousStop);
    }
    bool drainDeviceWrites(const Binding &id,const UserdBlock &b) override {
        assert(current(id,b) && sim.get()==sim.put() && sim.put()==(drains ? drains+1 : 0));
        ++drains;
        if (fault==UserdFault::changedGet) sim.setGet(26);
        if (fault==UserdFault::changedPut) sim.setPut(1);
        if (fault==UserdFault::late) sim.time+=TrainingRun::stepUs;
        return fault!=UserdFault::drain;
    }
    bool revoke(const Binding &id) override {
        sim.badStop=fault==UserdFault::ambiguousStop;
        if (schedule) schedule->retire(sim.in);
        return sim.stopAndInvalidate(id);
    }
    void isolate(const Binding &id) override { sim.quarantine(id); }
    bool resetConfirmed(const Binding &id) const override { return sim.independentlyReset(id); }
};

struct Device final : channel::SchedulerPort {
    const frame::Arena &arena;
    frame::Grant grant;
    const channel::Image &image;
    Port &sim;
#ifdef ORCHARD_UPLOAD_WINDOW
    const uint8_t *readback=nullptr;
#endif
    uint8_t snapshot[page]{};
    uint32_t words[7*4]{};
    channel::ChannelReading next{};
    unsigned writes=0,waits=0,samples=0;
    unsigned failAt=0,fault=0;
    Device(const frame::Arena &a,frame::Grant g,const channel::Image &b,Port &p)
        :arena(a),grant(g),image(b),sim(p) {}
    bool inspect(const Binding &id,channel::ScheduleReadback &r) override {
        sim.check(id);
        gr::Reservation slot{};
        assert(arena.runlist(grant,sim.in,slot) && slot.bytes==page);
#ifdef ORCHARD_UPLOAD_WINDOW
        if (readback) std::memcpy(snapshot,readback,page);
        else
#endif
        std::memcpy(snapshot,image.runlist,sizeof(image.runlist));
        const unsigned route=driven%channel::fifo::lists;
        r.before={grant.generation,grant.ticket,sim.in.routing->image.ordinal+1,slot.offset,route,3,true,true};
        r.after=r.before;
        ++r.after.ordinal;
        r.page=snapshot;
        r.bytes=sizeof(snapshot);
        next={grant.generation,grant.ticket,r.after.ordinal,0,grant.channel,grant.group,route,
              0,0,0,true,true,true,true};
#ifdef ORCHARD_GR_ORACLE
        reference_fifo(slot.offset,route,sim.in.slots.instanceVram,grant.group,grant.channel,words);
#endif
        if (fault==1) snapshot[page-1]=1;
        if (fault==2) sim.time+=channel::Runlist::budgetUs;
        return fault!=3;
    }
    bool sample(const Binding &id,channel::ChannelReading &r) override {
        sim.check(id);
        assert(sim.bound && writes<=7);
        ++samples;
        ++next.ordinal;
        next.nowUs=++sim.time;
        r=next;
        if (samples==failAt) {
            if (fault==4) return false;
            if (fault==5) ++r.nowUs;
            if (fault==6) r.ticket++;
            if (fault==7) sim.time+=channel::Runlist::budgetUs;
        }
        return true;
    }
    bool perform(const Binding &id,const channel::ChannelReading &r,channel::ChannelCommand c,
                 SubmissionWindow window) override {
        sim.check(id);
        assert(window.open(sim.time) && sim.bound && r.ordinal==next.ordinal && r.nowUs==sim.time);
        if (c.action==Action::wait) {
            assert(!c.offset && (next.schedule || next.preemption));
            ++waits;
            next.schedule=next.preemption=0;
        } else {
            const Action expected[]={Action::bind,Action::start,Action::insert,Action::stop,
                                     Action::preempt,Action::remove,Action::unbind};
            assert(writes<7 && c.action==expected[writes]);
#ifdef ORCHARD_GR_ORACLE
            const uint32_t *w=words+4*writes;
            assert(w[0]==c.offset && w[1]==c.mask && w[2]==c.data && w[3]==c.tail);
#endif
            if (c.action==Action::bind || c.action==Action::unbind) next.instance=c.data;
            if (c.action==Action::insert || c.action==Action::remove) next.schedule=1<<20;
            if (c.action==Action::preempt) next.preemption=1<<20;
            ++writes;
        }
        if (samples==failAt && fault==8) sim.time+=channel::Runlist::budgetUs;
        return !(samples==failAt && fault==9);
    }
};
