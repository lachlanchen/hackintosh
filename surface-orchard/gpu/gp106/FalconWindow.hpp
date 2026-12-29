// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_FALCON_WINDOW) || defined(ORCHARD_BOARD_WINDOW) || defined(ORCHARD_PMU_WINDOW)
#error "Separate controller window, never part of the read-only board driver"
#endif
#include "FalconBoot.hpp"
#include "FalconRoute.hpp"
#include "FifoPage.hpp"

namespace orchard::pascal::frame::acr {
struct Views {
    channel::FifoPage unit,regions;
};
struct Hold {
    Controllers routes;
    Unit unit;
    Attempt attempt;
    Views views;
};

// Only a serialized board worker may supply these mappings. Its pin
// covers the immutable verified images, both readbacks, uncached pages,
// reset, FB selector, interrupt and DMA ownership. No release on error.
class ControllerOwner {
public:
    virtual bool acquire(const Controllers &,Unit,const Attempt &,const Layout &,
                         const firmware::Bootstrap &,Views &)=0;
    virtual bool held(const Hold &,const firmware::sec2boot::Lease *,
                      firmware::sec2boot::Stamp &)=0;
    virtual bool events(const Hold &)=0;
protected:
    ~ControllerOwner()=default;
};

// Hardware operations are private to the typed worker methods below.
// A fence orders the CPU accesses, not completion of posted device writes.
class RegisterWords final {
    template<class> friend class ControllerWindow;
    template<class> friend class GraphicsWindow;
#ifdef ORCHARD_UPLOAD_SYNC
    template<class> friend class QueueWindow;
#endif
    static bool read(channel::FifoPage p,uint32_t offset,uint32_t &word) {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        word=p.words[offset/4];
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return true;
    }
    static bool write(channel::FifoPage p,uint32_t offset,uint32_t word) {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        p.words[offset/4]=word;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return true;
    }
};

template<class Words>
class ControllerWindow final : private BootPort, private firmware::sec2boot::QueuePort {
    template<class> friend class GraphicsWindow;
    template<class> friend class QueueWindow;
    using Stamp=firmware::sec2boot::Stamp;
    using Permit=firmware::sec2boot::Permit;
    using Lease=firmware::sec2boot::Lease;
    using Input=firmware::sec2boot::Input;
    using Output=firmware::sec2boot::Output;
    using Page=channel::FifoPage;
    static constexpr uint32_t fb=regionSelector&~uint32_t(page-1), selector=regionSelector-fb;
    static_assert(page==4096 && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__);
public:
    ControllerWindow(ControllerOwner &d,const firmware::Bootstrap &image,
                     const route::Snapshot &a,const route::Snapshot &b)
        : device_(d), image_(image), space_(*this), boot_(space_,*this,image_) {
        enabled_=controllers(a,b,routes_);
    }
    ControllerWindow(const ControllerWindow &)=delete;
    ControllerWindow &operator=(const ControllerWindow &)=delete;
    Space &space() { return space_; }
    BootstrapEngine &boot() { return boot_; }
    bool usable() const {
        using State=BootstrapEngine::State;
        const State state=boot_.state();
        return enabled_ && space_.phase_!=Space::Phase::failed &&
               state!=State::refused && state!=State::isolated && state!=State::unloaded;
    }
private:
    ControllerOwner &device_;
    const firmware::Bootstrap &image_;
    Space space_;
    BootstrapEngine boot_;
    Controllers routes_{};
    Hold hold_{};
    uint64_t last_=0;
    bool enabled_=false,active_=false,events_=false,started_=false;

    bool lost() {
        enabled_=false;
        return false;
    }
    template<class T>
    static bool outside(Page p,const T &storage) {
        const auto a=reinterpret_cast<uintptr_t>(p.words),b=reinterpret_cast<uintptr_t>(&storage);
        return a<b ? b-a>=page : a-b>=sizeof(T);
    }
    bool separate(Page p) const {
        return outside(p,*this) && outside(p,image_) && outside(p,device_);
    }
    bool mapped(Unit u,const Views &v) const {
        if (!v.unit.exact(u==Unit::sec2 ? sec2Page : pmuPage) || !separate(v.unit)) return false;
        if (u==Unit::pmu) return !v.regions.words && !v.regions.barOffset && !v.regions.length &&
            v.unit.words!=hold_.views.unit.words && v.unit.words!=hold_.views.regions.words;
        return v.regions.exact(fb) && v.unit.words!=v.regions.words && separate(v.regions);
    }
    bool claim(Unit u,const Attempt &a,const Layout &l,const firmware::Bootstrap &i) override {
        Views v{};
        // The live queue can have advanced after the boot engine's last poll.
        if (!enabled_ || &i!=&image_ || &l!=&space_.layout_ || a.generation!=routes_.generation ||
            a.issuedUs<last_ ||
            (u==Unit::sec2 ? active_ : (!active_ || hold_.unit!=Unit::sec2)) ||
            space_.phase_!=Space::Phase::binding || !device_.acquire(routes_,u,a,l,i,v) ||
            space_.phase_!=Space::Phase::binding || !mapped(u,v)) return lost();
        hold_={routes_,u,a,v};
        last_=a.issuedUs;
        active_=true;
        events_=started_=false;
        return true;
    }
    bool valid(bool queue) const {
        if (!active_ || !enabled_) return false;
        if (!queue) return space_.phase_==Space::Phase::binding;
        return hold_.unit==Unit::sec2 && started_ && events_ &&
               (space_.phase_==Space::Phase::confirmed || space_.phase_==Space::Phase::started);
    }
    bool timed(Permit p,bool queue,const Lease *lease=nullptr,Stamp *sample=nullptr) {
        Stamp now{};
        const auto &a=hold_.attempt;
        if (!valid(queue) || p.generation!=a.generation || p.ticket!=a.ticket ||
            p.earliestUs<a.issuedUs || p.earliestUs>=p.beforeUs || last_>=p.beforeUs ||
            !device_.held(hold_,lease,now) || !valid(queue) ||
            now.generation!=a.generation || now.us<last_ || now.us<p.earliestUs ||
            now.us>=p.beforeUs) return lost();
        last_=now.us;
        if (sample) *sample=now;
        return true;
    }
    bool accepts(Access a) const {
        return a.unit==hold_.unit && a.reset==hold_.attempt.reset && a.domain==hold_.attempt.domain;
    }
    bool owned(Access a,Stamp &s) override {
        return (accepts(a) && timed(a.permit,false,nullptr,&s)) || lost();
    }
    bool readWord(Permit p,bool queue,Page view,uint32_t offset,uint32_t &value) {
        uint32_t word=0;
        if (offset>=page || offset%4 || !timed(p,queue) ||
            !Words::read(view,offset,word) || !timed(p,queue)) return lost();
        value=word;
        return true;
    }
    bool writeWord(Permit p,bool queue,Page view,uint32_t offset,uint32_t value) {
        return (offset<page && !(offset%4) && timed(p,queue) &&
                Words::write(view,offset,value) && timed(p,queue)) || lost();
    }
    bool read(Access a,Status reg,uint32_t &value) override {
        if (!accepts(a) || (a.unit==Unit::pmu ?
            (reg==Status::sec2Debug || reg==Status::index || reg==Status::request) :
             reg==Status::pmuDebug)) return lost();
        return readWord(a.permit,false,hold_.views.unit,uint32_t(reg),value);
    }
    bool write(Access a,Command reg,uint32_t value) override {
        if (!accepts(a) || (a.unit==Unit::pmu ?
            (reg==Command::sec2Instance || reg==Command::index || reg==Command::request ||
             reg==Command::alias || reg==Command::clearMask) :
            (reg==Command::pmuInstance || reg>=Command::ucode))) return lost();
        const bool start=events_ && (reg==Command::control || reg==Command::alias);
        if (started_ || (events_ && (!start || value!=2)) ||
            !writeWord(a.permit,false,hold_.views.unit,uint32_t(reg),value)) return lost();
        if (start) started_=true;
        return true;
    }
    bool protectedRegion(Access a,uint32_t &first,uint32_t &end) override {
        const Page view=hold_.views.regions;
        if (!accepts(a) || a.unit!=Unit::sec2 || events_) return lost();
        // Save only the index, never echo the contents of a bank. Read
        // back each selection, including restoration, under the same hold.
        // On loss the mapping stays isolated; do not issue a cleanup write.
        const auto p=a.permit;
        uint32_t old=0,lo=0,hi=0,restored=0;
        if (!readWord(p,false,view,selector,old) || old==UINT32_MAX) return lost();
        old&=15u;
        if (!writeWord(p,false,view,selector,2) ||
            !readWord(p,false,view,selector,lo) || (lo&15u)!=2 ||
            !writeWord(p,false,view,selector,3) ||
            !readWord(p,false,view,selector,hi) || (hi&15u)!=3 ||
            !writeWord(p,false,view,selector,old) ||
            !readWord(p,false,view,selector,restored) || restored==UINT32_MAX ||
            (restored&15u)!=old) return lost();
        first=lo;
        end=hi;
        return true;
    }
    bool allowServiceEvents(Access a) override {
        if (!accepts(a) || a.unit!=Unit::sec2 || events_ || !timed(a.permit,false) ||
            !device_.events(hold_) || !timed(a.permit,false)) return lost();
        events_=true;
        return true;
    }
    bool owned(const Lease &l,Stamp &s) override {
        const auto t=l.authenticatedAt;
        return timed({t.generation,l.ticket,t.us,UINT64_MAX},true,&l,&s);
    }
    bool read(Permit p,Input reg,uint32_t &v) override {
        return readWord(p,true,hold_.views.unit,uint32_t(reg),v);
    }
    bool write(Permit p,Output reg,uint32_t v) override {
        return writeWord(p,true,hold_.views.unit,uint32_t(reg),v);
    }
};
}
