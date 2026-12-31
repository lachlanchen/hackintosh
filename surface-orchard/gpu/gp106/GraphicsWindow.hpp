// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_FECS_WINDOW) || defined(ORCHARD_ACR_DMA)
#error "Separate graphics controller object only"
#endif
#include "FalconWindow.hpp"
#include "FirstSpace.hpp"
#include "StatusWord.hpp"

namespace orchard::pascal::frame::acr {
struct GraphicsViews { channel::FifoPage fecs, gpccs; };
struct InstanceViews { const initial::Mirror *first, *second; };
struct SavedViews {
    uint64_t pointer;
    firmware::Bytes scratch, context;
#ifdef ORCHARD_INSTANCE_WINDOW
    uint64_t vram=0;
#endif
};

// The original exclusive controller owner must keep GR powered, out of
// reset, initialized and interrupt-serviced. All readbacks are independent,
// frozen host copies, never mappings into BAR memory or the staging buffer.
class GraphicsOwner : public ControllerOwner {
public:
    virtual bool graphics(const Hold &,GraphicsViews &)=0;
    virtual bool stable(const Hold &,const GraphicsViews &)=0;
    virtual bool install(const Hold &,const initial::Input &,InstanceViews &)=0;
    // Includes the post-bind scratch header and GP106 context generation.
    virtual bool generate(const Hold &,const initial::Input &,gr::fecs::Binding &observed)=0;
    // Clear and read back the instance pointer only after WFI save and invalidation.
    virtual bool saved(const Hold &,const initial::Input &,SavedViews &)=0;
protected:
    ~GraphicsOwner()=default;
};

template<class Words>
class GraphicsWindow final {
    template<class> friend class BoundWindow;
    using Session=gr::fecs::Session;
    using Stamp=firmware::sec2boot::Stamp;
    using Turn=firmware::sec2boot::ControllerTurn;
    using Page=channel::FifoPage;
    using Phase=Space::Phase;
    using Engine=BootstrapEngine::State;
    static constexpr unsigned fecs=0x409000, gpccs=0x41a000;
    static constexpr unsigned cpu=0x100, dma=0x10c, alias=0x130;
    static constexpr unsigned arg=0x500, method=0x504, mailbox=0x800, current=0xb00;
    static constexpr uint32_t validContext=1u<<31;
public:
    using State=Session::State;
    GraphicsWindow(ControllerWindow<Words> &controller,GraphicsOwner &owner)
        : w_(controller),owner_(owner),space_(w_.space_),session_(space_.session_) {}
    GraphicsWindow(const GraphicsWindow &)=delete;
    GraphicsWindow &operator=(const GraphicsWindow &)=delete;
    State state() const { return session_.state(); }
    const gr::Input *channel() const {
        return state()==State::complete && space_.channelArena() && w_.usable() ? &input_ : nullptr;
    }
    [[nodiscard]] bool begin(const Backing &b) {
        Turn turn(w_.boot_.busy_);
        if (!turn || state()!=State::initial || !space_.complete() || !space_.same(b) ||
            !live() || !owner_.graphics(w_.hold_,views_) || !live() ||
            !mapped(views_.fecs,fecs) || !mapped(views_.gpccs,gpccs) ||
            views_.fecs.words==views_.gpccs.words) return fail();
        uint32_t clear;
        if (!idle(views_.gpccs) || !idle(views_.fecs) || !read(views_.fecs,mailbox,clear) ||
            clear || space_.handoff(b,clear)!=&session_) return fail();
        expected_=Phase::handed;
        if (!write(views_.fecs,mailbox,0) || !zero(mailbox) ||
            !write(views_.gpccs,dma,0) || !write(views_.fecs,dma,0) ||
            !start(views_.gpccs) || !start(views_.fecs)) return fail();
        return true;
    }

    // One poll or one complete method per call. No spin inside the driver.
    [[nodiscard]] bool step(const Backing &b) {
        Turn turn(w_.boot_.busy_);
        if (!turn || !space_.same(b) || state()==State::initial || !check()) return fail();
        switch (state()) {
        case State::starting:
        case State::pending: {
            uint32_t value;
            return (read(views_.fecs,mailbox,value) && session_.observe(now_,ordinal_,value)) || fail();
        }
        case State::ready: return submit() || fail();
        case State::bound: return generate() || fail();
        case State::saved: return capture() || fail();
        default: return fail();
        }
    }

    [[nodiscard]] bool place(const Backing &b,const gr::Routing &route,
                             const channel::Mappings &maps,uint32_t tag) {
        Turn turn(w_.boot_.busy_);
        if (!turn || state()!=State::sized || !space_.same(b) || !tag || !check()) return fail();
        route_=route;
        Placement placed{};
        if (!space_.place(b,route_,maps,grant_,placed)) return fail();
        // A placed address space normally allows PMU unload. Hold that
        // transition closed until the context is actually saved and detached.
        expected_=space_.phase_=Phase::capturing;
        input_={&route_,b.generation,placed.storage.slots,maps,tag,placed.workspace,{}};
        if (!check() || !session_.prepare(now_,placed.storage,binding_)) return fail();
        InstanceViews pair{};
        const auto in=initialSpace();
        if (!check() || !owner_.install(w_.hold_,in,pair) || !check() ||
            !mirror(pair.first) || !mirror(pair.second) ||
            !apart(pair.first,sizeof(*pair.first),pair.second,sizeof(*pair.second)) ||
            !initial::inspect(in,*pair.first) || !initial::inspect(in,*pair.second) ||
            !check()) return fail();
        return true;
    }
private:
    ControllerWindow<Words> &w_;
    GraphicsOwner &owner_;
    Space &space_;
    Session &session_;
    GraphicsViews views_{};
    Phase expected_=Phase::started;
    Stamp now_{};
    uint32_t ordinal_=0;
    Grant grant_{};
    gr::Routing route_{};
    gr::Input input_{};
    gr::fecs::Binding binding_{};

    bool fail() {
        w_.boot_.cancel();
        return w_.lost();
    }
    bool live() const {
        return w_.usable() && w_.boot_.state()==Engine::service && w_.active_ && w_.started_ &&
            w_.events_ && w_.hold_.unit==Unit::sec2 && &w_.device_==&owner_ &&
            space_.phase_==expected_;
    }
    bool check() {
        if (!live() || !owner_.stable(w_.hold_,views_) || !live() ||
            !owner_.held(w_.hold_,nullptr,now_) || !live() ||
            now_.generation!=w_.hold_.attempt.generation || now_.us<w_.last_ ||
            (expected_!=Phase::started && !session_.tick(now_))) return false;
        w_.last_=now_.us;
        return true;
    }
    bool mapped(Page p,unsigned offset) const {
        return p.exact(offset) && w_.separate(p) && w_.outside(p,*this) &&
               p.words!=w_.hold_.views.unit.words && p.words!=w_.hold_.views.regions.words;
    }
    bool read(Page p,unsigned reg,uint32_t &value) {
        return reg<page && !(reg%4) && check() && Words::read(p,reg,value) && check() &&
               mmio::readable(value);
    }
    bool write(Page p,unsigned reg,uint32_t value) {
        return reg<page && !(reg%4) && check() && Words::write(p,reg,value) && check();
    }
    bool idle(Page p) {
        uint32_t value;
        return read(p,dma,value) && !(value&6) && read(p,cpu,value) && !(value&2);
    }
    bool zero(unsigned reg) {
        uint32_t value;
        return read(views_.fecs,reg,value) && !value;
    }
    bool start(Page p) {
        uint32_t value;
        return read(p,cpu,value) && !(value&2) && write(p,(value&0x40) ? alias : cpu,2);
    }
    initial::Input initialSpace() const { return {space_.arena_,grant_,input_,binding_}; }
    static bool apart(const volatile void *a,size_t n,const volatile void *b,size_t m) {
        const auto x=reinterpret_cast<uintptr_t>(a), y=reinterpret_cast<uintptr_t>(b);
        return x && y && x<=UINTPTR_MAX-n && y<=UINTPTR_MAX-m && (x<y ? y-x>=n : x-y>=m);
    }
    bool host(const void *p,size_t n) const {
        return n && apart(p,n,this,sizeof(*this)) && apart(p,n,&w_,sizeof(w_)) &&
            apart(p,n,&w_.image_,sizeof(w_.image_)) && apart(p,n,views_.fecs.words,page) &&
            apart(p,n,views_.gpccs.words,page) && apart(p,n,w_.hold_.views.unit.words,page) &&
            apart(p,n,w_.hold_.views.regions.words,page);
    }
    bool mirror(const initial::Mirror *p) const { return host(p,sizeof(*p)); }
    // While bound, only the original worker may advance the larger GR
    // program. A partial batch is not an acknowledgment of generation.
    template<class Worker>
    bool batch(const Backing &b,Worker &worker) {
        Turn turn(w_.boot_.busy_);
        uint32_t ctx;
        bool ready=false;
        if (!turn || !space_.same(b) || state()!=State::bound ||
            !read(views_.fecs,current,ctx) || ctx!=binding_.instance ||
            !worker.advance(w_.hold_,ready) || !check() ||
            !read(views_.fecs,current,ctx) || ctx!=binding_.instance) return fail();
        return !ready || generate() || fail();
    }
    bool submit();
    bool generate();
    bool capture();
};

template<class Words>
bool GraphicsWindow<Words>::submit() {
    gr::fecs::Request q{};
    uint32_t old=0,cleared;
    if (!session_.request(q) || q.ordinal!=ordinal_+1) return false;
    if (q.ordinal>=5) {
        uint32_t ctx;
        if (!read(views_.fecs,current,ctx) ||
            (q.ordinal==5 ? bool(ctx&validContext) : ctx!=binding_.instance)) return false;
    }
    if (q.clearMask!=UINT32_MAX && !read(views_.fecs,mailbox,old)) return false;
    if (!write(views_.fecs,mailbox,old&~q.clearMask) ||
        !read(views_.fecs,mailbox,cleared) || cleared!=(old&~q.clearMask) ||
        !write(views_.fecs,arg,q.argument) || !write(views_.fecs,method,q.method) ||
        !session_.published(now_,q,cleared)) return false;
    ordinal_=q.ordinal;
    return true;
}

template<class Words>
bool GraphicsWindow<Words>::generate() {
    uint32_t ctx;
    gr::fecs::Binding observed{};
    return read(views_.fecs,current,ctx) && ctx==binding_.instance &&
        owner_.generate(w_.hold_,initialSpace(),observed) && check() &&
        read(views_.fecs,current,ctx) && ctx==binding_.instance &&
        session_.generated(now_,observed);
}

template<class Words>
bool GraphicsWindow<Words>::capture() {
    uint32_t ctx;
    SavedViews data{UINT64_MAX,{},{}};
    if (!read(views_.fecs,current,ctx) || ctx!=binding_.instance ||
        !write(views_.fecs,current,ctx&~validContext) ||
        !read(views_.fecs,current,ctx) || ctx!=(binding_.instance&~validContext) ||
        !owner_.saved(w_.hold_,initialSpace(),data) || !check() ||
        !host(data.scratch.p,data.scratch.size) || !host(data.context.p,data.context.size) ||
#ifdef ORCHARD_INSTANCE_WINDOW
        !session_.finishRegion(now_,data.pointer,data.vram,data.scratch,data.context,input_) ||
#else
        !session_.finish(now_,data.pointer,data.scratch,data.context,input_) ||
#endif
        !space_.arena_.contains(grant_,input_)) return false;
    expected_=space_.phase_=Phase::placed;
    return true;
}
}
