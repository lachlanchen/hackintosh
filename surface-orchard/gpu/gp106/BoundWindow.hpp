// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_BOUND_WINDOW)
#error "Only for the isolated GP106 context object"
#endif
#include "GraphicsWindow.hpp"
#include "GrBound.hpp"
#include "GrTable.hpp"
#ifdef ORCHARD_UPLOAD_WINDOW
#include "FifoRegisters.hpp"
#endif
#ifdef ORCHARD_RESIDENT_WINDOW
#include "Resident.hpp"
#endif
#ifdef ORCHARD_DEVICE_WINDOW
#include "CopyStatus.hpp"
#ifndef ORCHARD_RESIDENT_WINDOW
#error "The queue owner requires in-flight context checks"
#endif
#endif

namespace orchard::pascal::frame::acr {
struct ContextViews {
    // Only MC and PFIFO status are read on the first two pages.
    static constexpr uint32_t offsets[]={
        0,0x2000,0x400000,0x404000,0x405000,0x406000,0x407000,0x408000,
        0x40a000,0x418000,0x419000,0x41b000,0x500000,0x503000,0x504000,
        0x505000,0x506000,0x508000,0x50b000,0x50c000,0x50d000,0x50e000
    };
    static constexpr unsigned count=sizeof(offsets)/sizeof(*offsets);
    channel::FifoPage pages[count];
    const route::Snapshot *first,*second;
    const gr::program::Tables *tables;
    const gr::program::Plan *plan;
    firmware::Bytes header;
};

class ContextOwner : public GraphicsOwner {
public:
    // Return the original TOP pair, whole-file authenticated and pinned
    // programs and a readback of the first 0x30 scratch bytes after bind.
    // stable() covers all of these resources until the controller retires.
    // generate() is now solely the post-program binding readback.
    virtual bool bound(const Hold &,const initial::Input &,ContextViews &)=0;
protected:
    ~ContextOwner()=default;
};

template<class Words>
class BoundWindow final {
    using Window=GraphicsWindow<Words>;
    using Step=gr::bound::Op;
    using Kind=gr::bound::Kind;
    using Page=channel::FifoPage;
    friend class GraphicsWindow<Words>;
    static constexpr unsigned timeout=0x404154, status=0x400700, enable=0x200, busy=0x40060c;
    static constexpr unsigned batchSize=32, maxWaits=4096;
public:
    using State=typename Window::State;
    BoundWindow(ControllerWindow<Words> &controller,ContextOwner &owner)
        : g_(controller,owner),owner_(owner) {}
    BoundWindow(const BoundWindow &)=delete;
    BoundWindow &operator=(const BoundWindow &)=delete;
    State state() const { return g_.state(); }
    const gr::Input *channel() const { return g_.channel(); }
#ifdef ORCHARD_UPLOAD_PORT
    Page fifoPage() const { return views_.pages[1]; }
    uint32_t fifoRoute() const { return list_; }
#ifdef ORCHARD_DEVICE_WINDOW
    uint32_t runQueues() const {
        // Run-queue indices are relative to this runlist. The mask
        // recovered from PBDMA_MAP instead names physical PBDMAs.
        return (1u<<__builtin_popcount(dmaMask_))-1;
    }
    bool observe(const Hold &h,const channel::Binding &id,const Page &slot,const Page &dma,
                 bool &idle,bool requireStopped) const {
        namespace r=channel::resident;
        namespace f=channel::fifo;
        namespace s=copy::status;
        if (!channel() || !dmaMask_ || (dmaMask_>>s::queues) || list_>=f::lists ||
            engine_<s::engine(0) || engine_>s::engine(s::engines-1) || (engine_%8) ||
            id.channel>=f::channels || id.runQueue>1 || !(runQueues()&(1u<<id.runQueue)) ||
            id.target!=channel::Target::video || id.bindWord()==UINT32_MAX ||
            !slot.exact(f::slotPage(id.channel)) || !dma.exact(s::dmaPage) ||
            !owner_.stable(h,g_.views_) || !channel()) return false;
        const auto *mc=views_.pages[0].words,*fifo=views_.pages[1].words,*gr=views_.pages[2].words;
        const auto *ccsr=slot.words+f::slot(id.channel)%page/4;
        // A same-device BAR0 read drains posted PCI writes. Cache and
        // TLB maintenance are separate operations in the aperture owner.
        auto sample=[&]() {
            s::Enables power{mc[s::mcEnable/4],mc[s::mcPb/4]};
            if (!power.valid() || !(power.mc&0x1000) || (power.pb&dmaMask_)!=dmaMask_) return false;
            const uint32_t bound=ccsr[0],control=ccsr[1];
            if ((bound && bound!=id.bindWord()) || !f::channelState(control,control&1) ||
                (!bound && (control&1))) return false;
            const uint32_t engine=fifo[engine_%page/4],work=gr[busy%page/4];
            if (!r::context(engine,id.channel,id.group) || !mmio::readable(work)) return false;
            if (r::executing(engine,work) || (engine&0xe000) || (control&0x10000002)) idle=false;
            for (unsigned i=0;i<s::queues;++i) {
                if (!(dmaMask_&(1u<<i))) continue;
                const uint32_t raw=dma.words[s::dma(i)%page/4];
                if ((raw&0xe0000000) || !r::context(raw,id.channel,id.group)) return false;
                if (raw&0xe000) idle=false;
            }
            const uint32_t ctx=g_.views_.fecs.words[Window::current/4];
            if (ctx && ctx!=(id.instance>>12) && ctx!=id.bindWord()) return false;
            if (ctx>>31) idle=false;
            if (requireStopped && (bound || !idle ||
                !f::complete(fifo[f::preempt%page/4]) ||
                !f::complete(fifo[f::status(list_)%page/4]))) return false;
            return !(fifo[r::interrupt%page/4]&~r::runlistEvent) &&
                !fifo[r::mmu%page/4] && !fifo[r::pbdma%page/4] && !gr[r::graphics%page/4];
        };
        idle=true;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        if (!sample()) return false;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return sample() && owner_.stable(h,g_.views_) && channel();
    }
#endif
#ifdef ORCHARD_RESIDENT_WINDOW
    bool resident(const Hold &hold,const channel::Binding &id,const Page &slot) const {
        namespace r=channel::resident;
        namespace f=channel::fifo;
        if (!channel() || list_>=f::lists || engine_<0x2640 || engine_>0x2680 ||
            ((engine_-0x2640)%8) || id.target!=channel::Target::video ||
            id.bindWord()==UINT32_MAX || id.channel>=f::channels ||
            !slot.exact(f::slotPage(id.channel)) || !owner_.stable(hold,g_.views_) || !channel())
            return false;
        const auto *ccsr=slot.words+f::slot(id.channel)%page/4;
        const auto *mc=views_.pages[0].words;
        const auto *fifo=views_.pages[1].words;
        const auto *gr=views_.pages[2].words;
        static_assert(ContextViews::offsets[0]==0 && ContextViews::offsets[1]==f::global &&
                      ContextViews::offsets[2]==0x400000);
        // Use only the already pinned BAR pages. Never acknowledge an
        // interrupt from the polling path. A runlist event isn't a fault.
        auto sample=[&]() {
            const uint32_t power=mc[enable/4];
            if (!mmio::readable(power) || !(power&0x1000) ||
                ccsr[0]!=id.bindWord() || !f::channelState(ccsr[1],true) ||
                !f::complete(fifo[f::preempt%page/4]) ||
                !f::complete(fifo[f::status(list_)%page/4]) ||
                !r::context(fifo[engine_%page/4],id.channel,id.group)) return false;
            const uint32_t ctx=g_.views_.fecs.words[Window::current/4];
            return (!(ctx&(1u<<31)) ? (!ctx || ctx==(id.instance>>12)) : ctx==id.bindWord()) &&
                !(fifo[r::interrupt%page/4]&~r::runlistEvent) &&
                !fifo[r::mmu%page/4] && !fifo[r::pbdma%page/4] && !gr[r::graphics%page/4];
        };
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        if (!sample()) return false;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return sample() && owner_.stable(hold,g_.views_) && channel();
    }
#endif
#endif
#ifdef ORCHARD_UPLOAD_WINDOW
    bool inactive(const Hold &hold) const {
        namespace fifo=channel::fifo;
        const auto *in=channel();
        if (!in || !owner_.stable(hold,g_.views_) || !channel()) return false;
        const auto *global=views_.pages[1].words;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        const bool idle=g_.views_.fecs.words[Window::current/4]==(in->slots.instanceVram>>12) &&
            fifo::complete(global[(fifo::preempt-fifo::global)/4]) &&
            fifo::complete(global[(fifo::status(list_)-fifo::global)/4]);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return idle;
    }
    bool disjoint(const volatile uint32_t *p,size_t n) const {
        return host(const_cast<const uint32_t *>(p),n);
    }
#endif
    [[nodiscard]] bool begin(const Backing &b) { return g_.begin(b); }
    [[nodiscard]] bool place(const Backing &b,const gr::Routing &r,
                             const channel::Mappings &m,uint32_t tag) {
        return g_.place(b,r,m,tag);
    }
    [[nodiscard]] bool step(const Backing &b) {
        return state()==State::bound ? g_.batch(b,*this) : g_.step(b);
    }
private:
    Window g_;
    ContextOwner &owner_;
    ContextViews views_{};
    gr::PatchPage patch_{};
    // Allocate this worker off-stack. The sequencer spans callbacks: it
    // must never obtain a later store from the owner's mutable plan.
    static_assert(sizeof(gr::program::Step)==4*sizeof(uint32_t));
    gr::program::Tables tables_{};
    gr::program::Plan plan_{};
    gr::bound::Sequence seq_{};
    Step waiting_{};
    uint32_t engine_=0,saved_=0;
#ifdef ORCHARD_UPLOAD_WINDOW
    uint32_t list_=0;
#ifdef ORCHARD_DEVICE_WINDOW
    uint32_t dmaMask_=0;
#endif
#endif
    unsigned gates_=0,waits_=0;
    bool pending_=false,cleared_=false,restored_=false;

    bool host(const void *p,size_t n) const {
        if (!g_.host(p,n) || !Window::apart(p,n,this,sizeof(*this))) return false;
        for (const auto &v:views_.pages) if (!Window::apart(p,n,v.words,page)) return false;
        return true;
    }
    template<class T> bool record(const T *p) const {
        return !(reinterpret_cast<uintptr_t>(p)%alignof(T)) && host(p,sizeof(T));
    }
    bool mappings() const {
        for (unsigned i=0;i<ContextViews::count;++i) {
            const auto p=views_.pages[i];
            if (!g_.mapped(p,ContextViews::offsets[i]) ||
                !Window::apart(p.words,page,this,sizeof(*this)) ||
                p.words==g_.views_.fecs.words || p.words==g_.views_.gpccs.words) return false;
            for (unsigned j=0;j<i;++j) if (views_.pages[j].words==p.words) return false;
        }
        return true;
    }
    bool start(const Hold &);
    bool advance(const Hold &,bool &);
    bool perform(Step,bool &);
#ifdef ORCHARD_RECORD_WINDOW
    // FECS setup precedes the first runlist submission. A quiet GR
    // engine is not ours if PFIFO already has a context or a switch.
    static bool unassigned(uint32_t engine) {
        return mmio::readable(engine) && !(engine&0xc000e000u);
    }
#endif
    bool idle(bool &);
    bool restore();
    Page select(unsigned key) const {
        for (unsigned i=0;i<ContextViews::count;++i)
            if ((key&~(page-1))==ContextViews::offsets[i]) return views_.pages[i];
        return {};
    }
    bool read(unsigned key,uint32_t &word) {
        const Page p=select(key);
        return p.words && g_.read(p,key&(page-1),word);
    }
    bool write(unsigned key,uint32_t value) {
        const Page p=select(key);
        return key>=0x400000 && key!=status && key!=busy && p.words &&
            g_.write(p,key&(page-1),value);
    }
};

template<class Words>
bool BoundWindow<Words>::start(const Hold &h) {
    auto &v=views_;
    if (!owner_.bound(h,g_.initialSpace(),v) || !g_.check() || !mappings() ||
        !record(v.first) || !record(v.second) || !record(v.tables) || !record(v.plan) ||
        v.header.size!=0x30 || !host(v.header.p,v.header.size)) return false;
    tables_=*v.tables;
    const auto &t=tables_;
    const firmware::Bytes inputs[]={t.noncontext,t.context,t.bundle,t.methods};
    for (auto b:inputs)
        if (!host(b.p,b.size)) return false;
    const auto *p=v.header.p;
    if (::orchard::gr::word(p+0x1c)!=1 || ::orchard::gr::word(p+0x20) ||
        ::orchard::gr::word(p+0x28) || ::orchard::gr::word(p+0x2c)) return false;
    Controllers c{};
    route::Routes routes{};
    if (!controllers(*v.first,*v.second,c) || c.generation!=h.routes.generation ||
        c.ordinal!=h.routes.ordinal || !(c.sec2==h.routes.sec2) ||
        !route::decode(*v.first,*v.second,routes) || routes.graphics.number>=9 ||
        top::enableMask(v.first->device,routes.graphics.number)!=0x1000 ||
        routes.capacity!=g_.grant_.channels || (routes.graphics.queueMask&~15u)) return false;
    engine_=0x2640+8*routes.graphics.number;
#ifdef ORCHARD_UPLOAD_WINDOW
    if (routes.graphics.list>=channel::fifo::lists) return false;
    list_=routes.graphics.list;
#ifdef ORCHARD_DEVICE_WINDOW
    dmaMask_=routes.graphics.queueMask;
#endif
#endif
    plan_=*v.plan;
    gr::Workspace w{};
    gr::fecs::Sizes sizes{};
    const auto &topology=g_.route_.image.topology;
    return g_.session_.sizes(sizes) && gr::workspace(topology,sizes.context,w) &&
        gr::encode(topology,w.buffers,patch_) &&
        seq_.start({&tables_,&plan_,&g_.route_,&patch_,c.generation,sizes.context,0}) && g_.check();
}

template<class Words>
bool BoundWindow<Words>::idle(bool &wait) {
    // The GR status read orders the later PFIFO status sample. A powered
    // down engine must not count as idle during a context capture.
    uint32_t posted,mc,engine,grBusy;
    if (!read(status,posted) || !read(enable,mc) || !(mc&0x1000) ||
        !read(engine_,engine) || (engine&0x40000000) ||
#ifdef ORCHARD_RECORD_WINDOW
        !unassigned(engine) ||
#endif
        !read(busy,grBusy)) return false;
#ifdef ORCHARD_RESIDENT_WINDOW
    wait=channel::resident::executing(engine,grBusy);
#else
    wait=(engine&0x8000) || (grBusy&1);
#endif
    return true;
}

template<class Words>
bool BoundWindow<Words>::restore() {
    uint32_t value;
    if (restored_ || !read(timeout,value) || value || !write(timeout,saved_) ||
        !read(timeout,value) || value!=saved_) return false;
    restored_=true;
    return true;
}

template<class Words>
bool BoundWindow<Words>::perform(Step op,bool &wait) {
    uint32_t value;
    wait=false;
    switch (op.kind) {
    case Kind::mcGate:
        // GP106 selects gp100_mc, which has no unk260 callback. Preserve
        // both ordering points without guessing a write to register 0x260.
        if (op.value!=gates_ || gates_>=2 || (gates_ && !restored_) ||
            !read(enable,value) || !(value&0x1000)) return false;
#ifdef ORCHARD_RECORD_WINDOW
        if (!read(engine_,value) || !unassigned(value)) return false;
#endif
        ++gates_;
        return true;
    case Kind::store:
        if (gates_!=1) return false;
        if (op.key==timeout && cleared_) return !op.value && restore();
        return write(op.key,op.value);
    case Kind::idle:
        return idle(wait);
    case Kind::modify:
        if (!op.mask || (op.value&~op.mask) || !read(op.key,value)) return false;
        return write(op.key,(value&~op.mask)|op.value);
    case Kind::saveAndClear:
        // sw_ctx itself sets this register. Only the value *after*
        // the full table and the first idle is valid for restoration.
        if (cleared_ || op.key!=timeout || !read(timeout,saved_) ||
            !write(timeout,0) || !read(timeout,value) || value) return false;
        cleared_=true;
        return true;
    case Kind::waitClear:
        if (op.key!=status || op.mask!=4 || !read(status,value)) return false;
        wait=value&op.mask;
        return true;
    }
    return false;
}

template<class Words>
bool BoundWindow<Words>::advance(const Hold &h,bool &ready) {
    if (!seq_.count() && !start(h)) return false;
    for (unsigned n=0;n<batchSize;++n) {
        if (!pending_ && !seq_.next(waiting_)) return false;
        if (!perform(waiting_,pending_)) return false;
        if (pending_) return ++waits_<=maxWaits;
        if (seq_.exhausted()) {
            if (gates_!=2 || !restored_ || waiting_.kind!=Kind::idle ||
                !gr::program::matches(tables_,plan_) ||
                __builtin_memcmp(&plan_,views_.plan,sizeof(plan_))) return false;
            ready=true;
            return true;
        }
    }
    return true;
}
}
