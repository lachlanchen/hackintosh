// SPDX-License-Identifier: MIT
// RAM only. Use the existing independent SEC2 ring and the C boot oracle.
#include "../gpu/gp106/FalconWindow.hpp"
#ifdef ORCHARD_FECS_WINDOW
#include "../gpu/gp106/GraphicsWindow.hpp"
#endif
#ifdef ORCHARD_BOUND_WINDOW
#include "../gpu/gp106/BoundWindow.hpp"
#endif
#ifdef ORCHARD_QUEUE_WINDOW
#include "../gpu/gp106/QueueWindow.hpp"
#endif
#include "gp106_sec2_board.inc"

namespace windowtest {
using namespace falconio;
using Page=orchard::pascal::channel::FifoPage;
using Snapshot=orchard::pascal::route::Snapshot;
using Stamp=sec2boot::Stamp;
using Lease=sec2boot::Lease;

static Snapshot table(uint64_t n) {
    Snapshot t{1,n,0x136000a1,0x540020,4096,
               {0x80400032,0x80104001,3,0x8c600032,0x80104001,0x4f,
                0x8000000eu|(14<<9)|(19<<15),0x80087005u|(7<<3),0x37},{}};
    t.runMask[2]=8;
    t.runMask[3]=4;
#ifdef ORCHARD_BOUND_WINDOW
    t.device[0]|=4|(12u<<9);
    t.channels=64;
#endif
    return t;
}

enum class Bad {
    none, route, generation, ticket, nullWord, unaligned, shortMap, offset, alias,
    wrongFB, noFB, pmuWithFB, pmuReuse, pmuSelector, moved, deadline, rollback, refused,
    badOld, badFirst, badEnd, staleFirst, staleEnd, stuck, gone
};

#ifdef ORCHARD_QUEUE_WINDOW
using Provider=QueueOwner;
#elif defined(ORCHARD_BOUND_WINDOW)
using Provider=ContextOwner;
#elif defined(ORCHARD_FECS_WINDOW)
using Provider=GraphicsOwner;
#else
using Provider=ControllerOwner;
#endif
struct Host final : Provider {
#ifdef ORCHARD_DEVICE_WINDOW
    bool isolated=false,resetDevice=false;
    void isolate(const Hold &h,frame::Grant g) override {
        assert(!isolated && h.unit==Unit::sec2 && g.ticket==5);
        isolated=true;
    }
    bool resetConfirmed(const Hold &h,frame::Grant g) const override {
        assert(isolated && h.unit==Unit::sec2 && g.ticket==5);
        return resetDevice;
    }
#endif
#ifdef ORCHARD_UPLOAD_WINDOW
    bool aperture(const Hold &,frame::Grant,UploadViews &) override;
    bool owns(const Hold &,frame::Grant,const UploadViews &) override;
    bool synchronize(const Hold &,frame::Grant,const UploadViews &,UploadSync) override;
#ifdef ORCHARD_UPLOAD_SYNC
    bool cacheIO(Page,uint32_t,bool,uint32_t &);
#endif
#endif
#ifdef ORCHARD_QUEUE_WINDOW
    BootMapping pinned{};
    unsigned matches=0,decline=0;
    bool mapping(const Backing &b,BootMapping &out) override {
        assert(b.ticket==backing.ticket && b.domain==backing.domain);
        out=pinned;
        return ++matches!=decline;
    }
#endif
    alignas(4096) uint32_t sec[1024]{},power[1024]{},fb[1024]{};
    Device d;
    sec2fixture::Board ring;
    Bad fault;
    uint32_t original=4,selector=4,end=0;
    unsigned regionWords=0;
    unsigned claims=0,checks=0,words=0,leaseChecks=0;
    bool service=false;
    explicit Host(Bad f,bool external) : ring(external ? sec2fixture::emem : 0,0,256), fault(f) {
        ring.immediate=true;
        d.seed=0x81000006;
    }

    Access access() const {
        return {d.unit,d.epoch.reset,d.epoch.domain,
                {d.epoch.generation,d.epoch.ticket,d.time,UINT64_MAX}};
    }
    bool acquire(const Controllers &r,Unit u,const Attempt &a,const Layout &l,
                 const Bootstrap &image,Views &v) override {
        assert(r.generation==1 && r.ordinal==37 && r.sec2.reset==(1u<<14) &&
               r.sec2.interrupt==(1u<<19) && r.sec2.fault==(1u<<7));
        ++claims;
        if (a.issuedUs<d.time) return false;
        if (!d.claim(u,a,l,image)) return false;
        if (u==Unit::pmu) {
            v.unit={power,pmuPage,4096};
            if (fault==Bad::pmuWithFB) v.regions={fb,0x100000,4096};
            if (fault==Bad::pmuReuse) v.unit.words=sec;
            if (fault==Bad::pmuSelector) v.unit.words=fb;
            return true;
        }
        v={{sec,sec2Page,4096},{fb,0x100000,4096}};
        sec[2]=0x200;
        sec[0x108/4]=a.hwcfg;
        switch (fault) {
        case Bad::nullWord: v.unit.words=nullptr; break;
        case Bad::unaligned: ++v.unit.words; break;
        case Bad::shortMap: --v.unit.length; break;
        case Bad::offset: v.unit.barOffset=pmuPage; break;
        case Bad::alias: v.regions.words=v.unit.words; break;
        case Bad::wrongFB: v.regions.barOffset=regionSelector; break;
        case Bad::noFB: v.regions={}; break;
        case Bad::refused: return false;
        default: break;
        }
        return true;
    }
    bool held(const Hold &h,const Lease *l,Stamp &s) override {
        assert(h.unit==d.unit && h.attempt.reset==d.epoch.reset && h.routes.ordinal==37);
        assert(h.views.unit.words==(d.unit==Unit::sec2 ? sec : power));
        ++checks;
        if (l) {
            assert(service && d.events && d.regions==2 && l->ticket==d.epoch.ticket);
            assert(sec2boot::reportMatches(l->load,false) &&
                   sec2boot::regionMatches(d.bank,l->start,l->limit));
            if (!leaseChecks++) {
                assert(l->authenticatedAt.us==d.time);
                ring.lease=*l;
            }
        }
        if (!d.owned(access(),s)) return false;
        if (fault==Bad::moved && checks==14) ++s.generation;
        if (fault==Bad::rollback && checks==14) s.us-=2;
        if (fault==Bad::deadline && checks==14) s.us+=3000000;
        ring.now=s;
        return true;
    }
    bool events(const Hold &h) override {
        assert(h.unit==Unit::sec2 && h.views.regions.words==fb);
        return d.allowServiceEvents(access());
    }

#ifdef ORCHARD_FECS_WINDOW
    alignas(4096) uint32_t fe[1024]{},gp[1024]{};
    bool graphics(const Hold &,GraphicsViews &) override;
    bool stable(const Hold &,const GraphicsViews &) override;
    bool install(const Hold &,const frame::initial::Input &,InstanceViews &) override;
    bool generate(const Hold &,const frame::initial::Input &,orchard::pascal::gr::fecs::Binding &) override;
    bool saved(const Hold &,const frame::initial::Input &,SavedViews &) override;
    bool graphicsIO(Page,uint32_t,bool,uint32_t &);
#endif
#ifdef ORCHARD_BOUND_WINDOW
    bool bound(const Hold &,const frame::initial::Input &,ContextViews &) override;
    bool boundIO(Page,uint32_t,bool,uint32_t &);
#endif
    bool io(Page p,uint32_t offset,bool write,uint32_t &word) {
        ++words;
        assert(offset<4096 && !(offset%4));
#ifdef ORCHARD_FECS_WINDOW
        if (p.words==fe || p.words==gp) return graphicsIO(p,offset,write,word);
#endif
#ifdef ORCHARD_BOUND_WINDOW
#ifdef ORCHARD_UPLOAD_SYNC
        if (p.barOffset==0x70000 || (p.words==fb && offset!=0xcd4)) return cacheIO(p,offset,write,word);
#endif
        if (p.words!=sec && p.words!=power && p.words!=fb) return boundIO(p,offset,write,word);
#endif
        if (p.words==fb) {
            assert(offset==0xcd4 && d.unit==Unit::sec2 && !d.events);
            assert(regionWords<14 && write==bool((regionWords%7)&1));
            switch (regionWords++%7) {
            case 0:
                assert(selector==original && !end);
                word=fault==Bad::badOld ? UINT32_MAX : (0xabc00000|selector);
                break;
            case 1:
                assert(word==2);
                selector=word;
                break;
            case 2:
                assert(selector==2);
                if (!d.protectedRegion(access(),word,end)) return false;
                word|=selector;
                if (fault==Bad::badFirst) word=UINT32_MAX;
                if (fault==Bad::staleFirst) word^=1;
                return true;
            case 3:
                assert(word==3);
                selector=word;
                break;
            case 4:
                assert(selector==3 && end);
                word=fault==Bad::badEnd ? UINT32_MAX : (end|selector);
                if (fault==Bad::staleEnd) word^=1;
                end=0;
                break;
            case 5:
                assert(word==original);
                if (fault!=Bad::stuck) selector=word;
                break;
            case 6:
                word=fault==Bad::gone ? UINT32_MAX : (0xabc00000|selector);
                break;
            }
            return d.event();
        }
        assert(p.words==(d.unit==Unit::sec2 ? sec : power) && selector==original && !end);
        if (service) {
            assert(d.events && d.unit==Unit::sec2 && leaseChecks);
            if (!(write ? ring.write(access().permit,sec2boot::Output(offset),word) :
                          ring.read(access().permit,sec2boot::Input(offset),word))) return false;
            return d.event();
        }
        if (!write) return d.read(access(),Status(offset),word);
        if (!d.write(access(),Command(offset),word)) return false;
        if (d.events) service=true;
        return true;
    }
};

// Inject completions only in this test; the real specialization has no hooks.
struct Bus {
    inline static thread_local Host *host=nullptr;
    static bool read(Page p,uint32_t offset,uint32_t &v) { return host->io(p,offset,false,v); }
    static bool write(Page p,uint32_t offset,uint32_t v) { return host->io(p,offset,true,v); }
};

template<class Words=Bus>
struct Trial {
    Host host;
    Bootstrap image{},expected{};
    Layout layout{};
    ControllerWindow<Words> driver;
    Engine &engine;

    explicit Trial(const Components &c,Bad f=Bad::none,bool ext=false)
        : Trial(c,f,ext,[](Host &h,Bootstrap &) -> Provider & { return h; }) {}
    template<class Attach> Trial(const Components &c,Bad f,bool ext,Attach attach)
        : host(f,ext), driver(attach(host,image),image,table(36),table(f==Bad::route ? 36 : 37)),
          engine(driver.boot()) {
        assert(!Bus::host);
        Bus::host=&host;
        assert(driver.usable()==(f!=Bad::route));
        constexpr frame::Sample a{1,1,0x136000a1,0x307},b{1,2,0x136000a1,0x307};
        const frame::Grant g{1,5,{high,64*1024*1024},64,1,1,0};
        Mirror staging{},first{},second{};
        assert(driver.space().prepare(a,b,g,backing,layout,staging));
        assert(stageBootstrap(c,layout.banks,layout.images,image));
        first=second=staging;
        assert(driver.space().confirm(backing,first,backing,second));
    }
    ~Trial() { Bus::host=nullptr; }

    bool through(State last) {
        for (unsigned i=0;i<10 && engine.state()!=last;++i) if (!engine.step(backing)) return false;
        assert(engine.state()==last);
        return true;
    }
    bool run(const Components &c,bool service) {
        Attempt a=load;
        if (host.fault==Bad::generation) ++a.generation;
        if (host.fault==Bad::ticket) ++a.ticket;
        if (!engine.load(backing,a) || !through(State::loaded)) return false;
        if (service) {
            const auto &r=host.ring.lease;
            if (!engine.service(backing,r.memory,r.queues)) return false;
            compareTrace(c,true,host.d,layout,expected);
            for (unsigned i=0;i<5;++i) if (!driver.space().step(backing)) return false;
            assert(driver.space().complete() && host.ring.commands==2 && host.ring.acks==3);
            assert(driver.usable() && host.claims==1 && host.leaseChecks>1);
        } else {
            compareTrace(c,false,host.d,layout,expected);
            if (!engine.unload(backing,unload) || !through(State::unloaded)) return false;
            compareTrace(c,false,host.d,layout,expected);
            assert(!driver.usable() && host.claims==2);
        }
        return true;
    }
    bool release(const Components &c,bool stale) {
        namespace graph=orchard::pascal::gr;
        auto &s=driver.space();
        auto *session=s.handoff(backing,0);
        if (!session) return false;
        const auto now=host.ring.now;
        assert(session->observe(now,0,1));
        for (unsigned i=1;i<=4;++i) {
            graph::fecs::Request r{};
            assert(session->request(r) && r.ordinal==i && session->published(now,r,0));
            if (i>1) assert(session->observe(now,i,4096));
        }
        graph::Routing route{};
        route.first={1,40,0x136000a1,5,{{0x409604,1},{0x502608,1},
                     {0x500c30,1},{0x500c34,0},{0x500c38,0}}};
        route.second=route.first;
        ++route.second.ordinal;
        assert(graph::distribution(route.first,route.second,route.image));
        orchard::pascal::channel::Mappings m{};
        m.fifoIOVA=3*4096;
        for (unsigned i=0;i<orchard::pascal::vm::pages;++i) m.training[i]=(4+i)*4096;
        frame::Grant grant{};
        frame::Placement placed{};
        assert(s.place(backing,route,m,grant,placed) && s.channelArena());
        // Simulate independent quiescence before the new owner is allowed in.
        host.service=host.d.events=false;
        auto stop=unload;
        stop.issuedUs=stale ? now.us-1 : now.us+1;
        if (!engine.unload(backing,stop) || !through(State::unloaded)) return false;
        compareTrace(c,false,host.d,layout,expected);
        return true;
    }
    void stopped() {
        assert(!driver.usable());
        const unsigned calls=host.d.calls,words=host.words;
        engine.cancel();
        assert(!engine.load(backing,load) && !engine.step(backing) && !driver.space().step(backing));
        assert(host.d.calls==calls && host.words==words && !driver.usable());
    }
};
}

static void verifyWindows(const Components &c) {
    using namespace windowtest;
    {
        // Exercise the actual volatile specialization on normal aligned RAM.
        Trial<RegisterWords> t(c);
        assert(t.engine.load(backing,load) && t.engine.state()==State::bind);
        const auto *p=t.host.sec;
        assert(p[0x48/4]==1 && p[0x54/4]==(0x40000000u|(t.layout.instance.offset>>12)) &&
               p[0x90/4]==0x10000 && p[0xa4/4]==8 && t.host.words==0);
        t.engine.cancel();
        t.stopped();
    }
    for (auto fault : {Bad::route,Bad::generation,Bad::ticket,Bad::nullWord,Bad::unaligned,
                       Bad::shortMap,Bad::offset,Bad::alias,Bad::wrongFB,Bad::noFB,
                       Bad::pmuWithFB,Bad::pmuReuse,Bad::pmuSelector,Bad::moved,
                       Bad::deadline,Bad::rollback,Bad::refused}) {
        Trial<> t(c,fault);
        assert(!t.run(c,false));
        if (fault<=Bad::noFB || fault==Bad::refused) assert(!t.host.words);
        t.stopped();
    }
    for (auto f:{Bad::badOld,Bad::badFirst,Bad::badEnd,Bad::staleFirst,Bad::staleEnd,
                 Bad::stuck,Bad::gone}) {
        Trial<> t(c,f);
        if (f==Bad::gone) t.host.selector=t.host.original=15;
        assert(!t.run(c,false) && !t.host.d.events && !t.host.d.queuesStarted);
        const unsigned stop=f==Bad::badOld ? 1 : (f==Bad::badFirst || f==Bad::staleFirst) ? 3 :
            (f==Bad::badEnd || f==Bad::staleEnd) ? 5 : 7;
        assert(t.host.regionWords==stop);
        t.stopped();
    }
    for (unsigned i=0;i<16;++i) {
        Trial<> t(c);
        t.host.selector=t.host.original=i;
        assert(t.run(c,false) && t.host.regionWords==14 && t.host.selector==i);
        t.engine.cancel();
        t.stopped();
    }
    for (bool stale:{true,false}) {
        Trial<> t(c);
        assert(t.run(c,true));
        assert(t.release(c,stale)!=stale);
        assert(t.host.claims==(stale ? 1u : 2u));
        t.stopped();
    }
    unsigned stops=0,words=0;
    for (unsigned n=0;n<3;++n) {
        const bool service=n!=0,external=n==2;
        unsigned calls;
        {
            Trial<> t(c,Bad::none,external);
            t.host.d.alias=external;
            assert(t.run(c,service));
            if (external) assert(t.release(c,false));
            calls=t.host.d.calls;
            words+=t.host.words;
            t.engine.cancel();
            t.stopped();
        }
        for (unsigned cut=1;cut<=calls;++cut) for (bool cancel:{false,true}) {
            Trial<> t(c,Bad::none,external);
            auto &d=t.host.d;
            d.alias=external;
            d.cut=cut;
            if (cancel) d.cancelTarget=&t.engine;
            const bool finished=t.run(c,service) && (!external || t.release(c,false));
            assert(!finished && d.calls==cut && d.failed);
            t.stopped();
            ++stops;
        }
    }
    std::printf("GP106 windows: %u register operations, %u interruptions, DMEM + EMEM. RAM only.\n",
                words,stops);
}
