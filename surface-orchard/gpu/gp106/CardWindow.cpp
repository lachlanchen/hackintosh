// SPDX-License-Identifier: MIT
#include "CardWindow.hpp"
#include "PCIState.hpp"
#include <mach/task.h>
#ifdef ORCHARD_RECORD_WINDOW
#ifdef KERNEL
#include <libkern/crypto/sha2.h>
#else
#include <CommonCrypto/CommonDigest.h>
#endif
#endif

namespace orchard::pascal::frame::acr {
namespace {
constexpr uint32_t barSize=16u<<20;
template<class Permit>
Config config(const Device &d,uint64_t generation,uint32_t base,uint16_t command,
              IODeviceMemory *bar,Permit permit) {
#include "BarState.inc"
}
bool apart(const volatile void *a,uint64_t n,const volatile void *b,uint64_t m) {
    const auto x=reinterpret_cast<uintptr_t>(a),y=reinterpret_cast<uintptr_t>(b);
    return x && y && x<=UINTPTR_MAX-n && y<=UINTPTR_MAX-m && (x<y ? y-x>=n : x-y>=m);
}
bool exact(channel::FifoPage a,channel::FifoPage b) {
    return a.words==b.words && a.barOffset==b.barOffset && a.length==b.length;
}
bool routed(const Controllers &a,const Controllers &b) {
    return a.generation==b.generation && a.ordinal==b.ordinal && a.sec2==b.sec2;
}
}

bool CardOwner::current() const {
    const auto &d=pins_.device;
    auto active=[&] {
        return (state_==State::opening || state_==State::ready || state_==State::exposed) &&
            __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==pins_.grant.generation &&
            d.binding.ready(reinterpret_cast<uintptr_t>(__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE))) &&
            !d.owner.isInactive() && !d.pci.isInactive() && !d.mapper.isInactive() &&
            pins_.domain.same(d.mapper);
    };
    return active() && leased(pins_) && active();
}

bool CardOwner::invalidate() const {
    if (state_==State::ready || state_==State::exposed) state_=State::invalid;
    return false;
}

bool CardOwner::provider() const {
    if (!current()) return false;
    const auto &p=pins_;
    const auto c=config(p.device,p.grant.generation,p.base,p.command,&p.bar,[this]{ return current(); });
    return c.card && !c.power && c.command==p.command && current();
}

bool CardOwner::valid(unsigned i) const {
    if (i>=used_) return false;
    const auto &m=maps_[i];
    const auto &v=m.view;
    const auto mode=kIOMapInhibitCache|(m.readOnly?kIOMapReadOnly:0);
    IOByteCount bytes=0;
    return m.handle && m.handle->getAddressTask()==kernel_task &&
        (m.handle->getMapOptions()&(kIOMapReadOnly|kIOMapCacheMask))==mode &&
        m.handle->getLength()==v.length &&
        m.handle->getVirtualAddress()==reinterpret_cast<uintptr_t>(v.words) &&
        m.handle->getPhysicalSegment(0,&bytes,kIOMemoryMapperNone)==pins_.base+v.barOffset &&
        bytes==v.length;
}

bool CardOwner::identified() const {
    if (!valid(0) || !current()) return false;
#ifdef ORCHARD_RECORD_WINDOW
    if (!decodeCurrent()) return false;
#endif
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const uint32_t id=maps_[0].view.words[0];
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return id==0x136000a1 && current();
}

bool CardOwner::range(unsigned first,unsigned last) const {
    if (!current() || first>=last || last>used_) return false;
    for (unsigned i=first;i<last;++i) if (!valid(i)) return false;
    return identified();
}

// Address and length originate only in open(). Never form a second
// mapping into the data aperture, even for a single FIFO page.
bool CardOwner::bind(unsigned i,uint32_t offset,uint32_t bytes,bool readOnly) {
    if (i!=used_ || i>=count || !bytes || bytes>barSize || offset>barSize-bytes ||
        (offset|bytes)%page || !provider() || (i && !identified())) return false;
    for (unsigned j=0;j<i;++j) {
        const auto &p=maps_[j].view;
        if (p.barOffset<offset+bytes && offset<p.barOffset+p.length) return false;
    }
    const IOOptionBits opts=kIOMapAnywhere|kIOMapUnique|kIOMapInhibitCache|(readOnly?kIOMapReadOnly:0);
    auto *h=pins_.bar.createMappingInTask(kernel_task,0,opts,offset,bytes);
    if (!h) return false;
    for (unsigned j=0;j<i;++j) {
        if (h==maps_[j].handle) {
            h->release();
            return false;
        }
    }
    auto *p=reinterpret_cast<volatile uint32_t *>(h->getVirtualAddress());
    maps_[used_++]={h,{p,offset,bytes},readOnly};
    if ((reinterpret_cast<uintptr_t>(p)%page) || !apart(p,bytes,this,sizeof(*this)) ||
        !valid(i) || !current() || !admits(p,bytes)) return false;
    for (unsigned j=0;j<i;++j)
        if (!apart(p,bytes,maps_[j].view.words,maps_[j].view.length)) return false;
    return provider() && valid(i) && identified();
}

bool CardOwner::drop() {
#ifdef ORCHARD_RECORD_WINDOW
    __builtin_memset(&programs_,0,sizeof(programs_));
    powerCapability_=0;
#endif
#ifdef ORCHARD_INSTANCE_WINDOW
    store_.clear();
#endif
    bool ok=true;
    while (used_) {
        auto &m=maps_[--used_];
        if (m.handle->unmap()!=kIOReturnSuccess) ok=false;
        OSSafeReleaseNULL(m.handle);
        m={};
    }
    state_=ok ? State::closed : State::unmapFailed;
    return ok;
}

bool CardOwner::close() {
    if ((state_!=State::ready && state_!=State::exposed && state_!=State::invalid) ||
        !quiesced(pins_)) return false;
    return drop();
}

bool CardOwner::open() {
    if (state_!=State::empty) return false;
    state_=State::opening;
    const auto &p=pins_;
    const auto &g=p.grant;
    const auto &b=p.backing;
    const auto &l=p.layout;
    auto reserve=[&] {
        if (!p.base || p.base%barSize || (p.command!=6 && p.command!=0x406) ||
            !g.generation || !g.ticket || !g.channels || g.channels>channel::fifo::channels ||
            g.channel>=g.channels || g.group>=g.channels || g.runQueue>1 ||
            !b.ticket || !b.domain || g.generation!=b.generation ||
            p.controllers.generation!=b.generation || !p.controllers.ordinal ||
            !p.controllers.sec2.valid() || p.boot.mapper!=&p.device.mapper ||
            !p.boot.memory || !p.boot.command || p.boot.bar!=p.base ||
            p.boot.command->getMemoryDescriptor()!=p.boot.memory || p.boot.memory->getLength()!=6*page ||
            !g.extent.offset || g.extent.bytes<=sizeof(Mirror) ||
            (g.extent.offset|g.extent.bytes)%page || g.extent.offset>UINT64_MAX-g.extent.bytes ||
            !l.banks.valid() || l.banks.shadowStart<g.extent.offset ||
            g.extent.offset+g.extent.bytes>l.banks.memoryLimit ||
            l.instance.offset!=g.extent.offset+g.extent.bytes-sizeof(Mirror) ||
            l.instance.bytes!=page || l.tables.offset!=l.instance.offset+page ||
            l.tables.bytes!=sizeof(Mirror)-page ||
            l.banks.shadowStart+l.banks.allocationBytes>l.instance.offset ||
            !l.images.loadVA || !l.images.unloadVA || !provider()) return false;
#ifdef ORCHARD_RECORD_WINDOW
        if (!capturePrograms() || !provider() || !retainDecode()) return false;
#endif
        for (unsigned i=0;i<context;++i)
            if (!bind(i,ContextViews::offsets[i],page,!i)) return false;
        namespace pr=channel::pramin;
        return bind(sec,sec2Page,page,false) && bind(fb,regionSelector&~(page-1),page,false) &&
            bind(pmu,pmuPage,page,false) && bind(fe,0x409000,page,false) &&
            bind(gp,0x41a000,page,false) && bind(selector,pr::selector&~(page-1),page,false) &&
            bind(slot,channel::fifo::slotPage(g.channel),page,false) &&
            bind(cache,barrier::flush::base,page,false) && bind(dma,copy::status::dmaPage,page,true) &&
            bind(data,pr::data,pr::span,false) && range(0,count) && provider();
    };
    if (!reserve()) {
        // Publication has not happened. No BAR write is possible yet.
        drop();
        return false;
    }
    state_=State::ready;
    return true;
}

bool CardOwner::same(const Backing &b) const {
    const auto &p=pins_.backing;
    return b.generation==p.generation && b.ticket==p.ticket && b.domain==p.domain &&
        b.unload==p.unload && !__builtin_memcmp(b.load,p.load,sizeof(p.load));
}

bool CardOwner::same(const Grant &g) const {
    const auto &p=pins_.grant;
    return p.extent.bytes>sizeof(Mirror) && g.generation==p.generation && g.ticket==p.ticket &&
        g.extent.offset==p.extent.offset && g.extent.bytes==p.extent.bytes-sizeof(Mirror) &&
        g.channel==p.channel && g.channels==p.channels && g.group==p.group && g.runQueue==p.runQueue;
}

bool CardOwner::mapping(const Backing &b,BootMapping &out) {
    if ((state_!=State::ready && state_!=State::exposed) || !same(b) || !current())
        return invalidate();
    const auto &d=pins_.device;
    OSObject *parent=d.pci.copyProperty("iommu-parent");
    auto *mapper=OSDynamicCast(IOMapper,parent);
    const bool held=mapper==&d.mapper && pins_.domain.same(*mapper);
    OSSafeReleaseNULL(parent);
    if (!held || pins_.boot.command->getMemoryDescriptor()!=pins_.boot.memory ||
        pins_.boot.memory->getLength()!=6*page || !current()) return invalidate();
    out=pins_.boot;
    return true;
}

bool CardOwner::acquire(const Controllers &r,Unit u,const Attempt &a,const Layout &l,
                        const firmware::Bootstrap &image,Views &out) {
    const bool load=u==Unit::sec2;
    const auto &b=pins_.backing;
    const auto &e=pins_.layout;
    if (load ? state_!=State::ready :
        (state_!=State::exposed || u!=Unit::pmu || unit_!=Unit::sec2)) return invalidate();
    if (!routed(r,pins_.controllers) || !a.issuedUs || a.issuedUs<attempt_.issuedUs ||
        a.reset<=attempt_.reset || !a.hwcfg || a.generation!=b.generation ||
        a.domain!=b.domain || a.ticket!=b.ticket || &image!=&pins_.image ||
        l.instance.offset!=e.instance.offset || l.instance.bytes!=e.instance.bytes ||
        l.tables.offset!=e.tables.offset || l.tables.bytes!=e.tables.bytes ||
        l.banks.shadowStart!=e.banks.shadowStart || l.banks.allocationBytes!=e.banks.allocationBytes ||
        l.banks.memoryLimit!=e.banks.memoryLimit || l.images.loadVA!=e.images.loadVA ||
        l.images.unloadVA!=e.images.unloadVA || !provider() || !range(0,count) ||
        !authorize(u,a,l,image) || !provider() || !range(0,count)) return invalidate();
    unit_=u;
    attempt_=a;
    state_=State::exposed;
    out=load ? Views{maps_[sec].view,maps_[fb].view} : Views{maps_[pmu].view,{}};
    return true;
}

bool CardOwner::same(const Hold &h) const {
    const auto &a=h.attempt;
    const bool load=unit_==Unit::sec2;
    return state_==State::exposed && h.unit==unit_ && routed(h.routes,pins_.controllers) &&
        a.generation==attempt_.generation && a.ticket==attempt_.ticket && a.domain==attempt_.domain &&
        a.reset==attempt_.reset && a.issuedUs==attempt_.issuedUs && a.hwcfg==attempt_.hwcfg &&
        exact(h.views.unit,maps_[load ? sec : pmu].view) &&
        exact(h.views.regions,load ? maps_[fb].view : Page{}) &&
        (load ? range(sec,fb+1) : range(pmu,pmu+1));
}

bool CardOwner::held(const Hold &h,const firmware::sec2boot::Lease *l,firmware::sec2boot::Stamp &out) {
    firmware::sec2boot::Stamp now{};
    if (!same(h) || (l && (unit_!=Unit::sec2 || l->ticket!=attempt_.ticket ||
        l->authenticatedAt.generation!=attempt_.generation)) || !observe(h,l,now) ||
        now.generation!=attempt_.generation || now.us<attempt_.issuedUs || !same(h)) return invalidate();
    out=now;
    return true;
}

bool CardOwner::graphics(const Hold &h,GraphicsViews &out) {
    if (unit_!=Unit::sec2 || servicing_ || !same(h) || !provider() || !range(fe,gp+1))
        return invalidate();
    servicing_=true;
    out={maps_[fe].view,maps_[gp].view};
    return true;
}

bool CardOwner::stable(const Hold &h,const GraphicsViews &v) {
    return (servicing_ && unit_==Unit::sec2 && exact(v.fecs,maps_[fe].view) &&
        exact(v.gpccs,maps_[gp].view) && same(h) && range(fe,gp+1) &&
        (!contextReady_ || range(0,context))) || invalidate();
}

bool CardOwner::bound(const Hold &h,const initial::Input &in,ContextViews &out) {
    ContextRecords info{};
    if (!servicing_ || unit_!=Unit::sec2 || contextReady_ || !same(h) ||
        !same(in.grant) || !provider() || !range(0,context) || !records(h,in,info) ||
        !info.first || !info.second || !info.tables || !info.plan ||
#ifdef ORCHARD_INSTANCE_WINDOW
        !header(h,in) ||
#else
        !info.header.p || info.header.size!=0x30 ||
#endif
        !same(h) ||
        !same(in.grant) || !provider() || !range(0,context)) return invalidate();
    for (unsigned i=0;i<context;++i) out.pages[i]=maps_[i].view;
    out.first=info.first;
    out.second=info.second;
    out.tables=info.tables;
    out.plan=info.plan;
#ifdef ORCHARD_INSTANCE_WINDOW
    out.header={store_.header,sizeof(store_.header)};
#else
    out.header=info.header;
#endif
    contextReady_=true;
    return true;
}

bool CardOwner::aperture(const Hold &h,Grant g,UploadViews &out) {
#ifdef ORCHARD_INSTANCE_WINDOW
    if (store_.pass!=Pass::saved) return invalidate();
#endif
    if (!contextReady_ || unit_!=Unit::sec2 || apertureReady_ || !same(h) ||
        !same(g) || !provider() || !range(0,count)) return invalidate();
    const auto &v=maps_[data].view;
    out={maps_[selector].view,maps_[slot].view,{v.words,v.barOffset,v.length},
         g.generation,g.ticket,maps_[cache].view,maps_[dma].view};
    apertureReady_=true;
    return true;
}

bool CardOwner::owns(const Hold &h,Grant g,const UploadViews &v) {
    return (apertureReady_ && unit_==Unit::sec2 && same(g) && v.generation==g.generation &&
        v.ticket==g.ticket && exact(v.selector,maps_[selector].view) &&
        exact(v.slot,maps_[slot].view) && exact(v.cache,maps_[cache].view) &&
        exact(v.dma,maps_[dma].view) &&
        exact({v.data.words,v.data.barOffset,v.data.length},maps_[data].view) &&
        same(h) && range(selector,count)) || invalidate();
}
#ifdef ORCHARD_INSTANCE_WINDOW
#include "InstanceWindow.inc"
#ifdef ORCHARD_RECORD_WINDOW
#include "RecordWindow.inc"
#endif
#endif
}
