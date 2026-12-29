// SPDX-License-Identifier: MIT
#include "CopyCard.hpp"
#include "CopyFlush.hpp"
#include "CopyStatus.hpp"
#include "PCIState.hpp"
#include "Pramin.hpp"
#include <IOKit/IOLib.h>
#include <IOKit/IOMapper.h>
#include <kern/clock.h>
#include <mach/task.h>

namespace orchard::pascal::copy {
namespace {
constexpr uint32_t barBytes=16u<<20;
Config barState(const frame::Device &d,uint64_t generation,uint32_t base,IODeviceMemory *&bar) {
#ifdef ORCHARD_NESTED_COPY
    auto pollingState=[&] { return copyConfig(d,generation); };
#endif
#include "BarState.inc"
}
uint32_t load(const volatile uint32_t *p) {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const auto v=*p;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return v;
}
bool same(channel::FifoPage a,channel::FifoPage b) {
    return a.words==b.words && a.barOffset==b.barOffset && a.length==b.length;
}
}

uint64_t Card::nowUs() const {
    uint64_t ticks=0,ns=0;
    clock_get_uptime(&ticks);
    absolutetime_to_nanoseconds(ticks,&ns);
    return ns/1000;
}

bool Card::tokens() const {
    return (phase_==Phase::reserving || phase_==Phase::active) &&
        (!device_.fence || device_.fence->intact()) &&
        __atomic_load_n(&hold_.epoch,__ATOMIC_ACQUIRE)==id_.generation &&
        __atomic_load_n(&hold_.fifoReady,__ATOMIC_ACQUIRE)==id_.generation &&
        __atomic_load_n(&hold_.ticket,__ATOMIC_ACQUIRE)==plan_.ticket;
}

bool Card::held() const {
    return tokens() && lease_.held(id_,plan_) && tokens();
}

bool Card::commandMatches(uint64_t generation,bool lead) const {
    if ((phase_!=Phase::fresh && phase_!=Phase::released) || count_ || unmapFailed_ ||
        !generation || !base_ || (base_&(barBytes-1)) ||
        (command_!=6 && command_!=0x406) || &hold_.mapper!=&device_.mapper ||
        &hold_.epoch!=&device_.epoch) return false;
    IODeviceMemory *bar=nullptr;
    const auto c=barState(device_,generation,base_,bar);
    const auto expected=lead ? command_ : uint16_t(command_&~4u);
    return c.card && !c.power && c.command==expected && bar;
}

bool Card::provider() const {
    if (!held() || !bar_) return false;
    auto *borrowed=bar_;
    const auto c=barState(device_,id_.generation,base_,borrowed);
    return c.card && !c.power && c.command==command_ && borrowed==bar_ && tokens();
}

bool Card::valid(const Mapping &m) const {
    auto *handle=m.handle;
    const auto &v=m.view;
    const IOOptionBits mode=kIOMapInhibitCache|(m.readOnly?kIOMapReadOnly:0);
    IOByteCount bytes=0;
    return handle && handle->getAddressTask()==kernel_task &&
        (handle->getMapOptions()&(kIOMapReadOnly|kIOMapCacheMask))==mode &&
        handle->getLength()==page && v.exact(v.barOffset) &&
        handle->getVirtualAddress()==reinterpret_cast<uintptr_t>(v.words) &&
        handle->getPhysicalSegment(0,&bytes,kIOMemoryMapperNone)==base_+v.barOffset && bytes==page;
}

bool Card::identity() const {
    // No owner callback between the final mapping check and these reads.
    using namespace status;
    const auto *r=idPage_.words;
    return count_ && same(maps_[0].view,idPage_) && valid(maps_[0]) && tokens() &&
        load(r)==0x136000a1 && tokens() && load(r+mcEnable/4)==enabled_ && tokens() &&
        load(r+mcPb/4)==queues_ && tokens() && !load(r+mcStall/4) && tokens() &&
        !load(r+mcNonstall/4) && tokens() && !load(r+mcLtc/4) && tokens();
}

bool Card::map(uint64_t offset,bool readOnly,Page &out) {
    if (offset%page || offset>=barBytes || !provider()) return false;
    for (unsigned i=0;i<count_;++i) {
        const auto &m=maps_[i];
        if (m.view.barOffset!=offset) continue;
        if (readOnly!=m.readOnly || !valid(m)) return false;
        out=m.view;
        return true;
    }
    if (count_>=sizeof(maps_)/sizeof(*maps_)) return false;
    IOOptionBits mode=kIOMapAnywhere|kIOMapUnique|kIOMapInhibitCache;
    if (readOnly) mode|=kIOMapReadOnly;
    auto *handle=bar_->createMappingInTask(kernel_task,0,mode,offset,page);
    if (!handle) return false;
    for (unsigned i=0;i<count_;++i) {
        if (maps_[i].handle!=handle) continue;
        handle->release(); // drop the second reference, unmap the original only once
        return false;
    }
    const auto prior=count_++;
    auto *words=reinterpret_cast<volatile uint32_t *>(handle->getVirtualAddress());
    auto &m=maps_[prior];
    m={handle,{words,offset,page},readOnly};
    if (!lease_.admits(words,page) || !window_.acceptsPage(words,this,sizeof(*this)) ||
        !provider() || !valid(m) || !tokens())
        return false;
    for (unsigned i=0;i<prior;++i)
        if (maps_[i].view.words==words) return false;
    out=m.view;
    return true;
}

bool Card::reserve(const Binding &id,const Placement &p,Views &out) {
    using namespace channel::pramin;
    if (phase_!=Phase::fresh || !base_ || (base_&(barBytes-1)) ||
        (command_!=6 && command_!=0x406) || &hold_.mapper!=&device_.mapper ||
        &hold_.epoch!=&device_.epoch || id.generation!=p.generation) return false;
    phase_=Phase::reserving;
    id_=id;
    plan_=p;
    if (!held()) return false;
    const auto c=barState(device_,id_.generation,base_,bar_);
    if (!c.card || c.power || c.command!=command_ || !map(0,true,idPage_) ||
        !tokens() || load(idPage_.words)!=0x136000a1 || !tokens()) return false;
    enabled_=load(idPage_.words+status::mcEnable/4);
    if (!tokens()) return false;
    queues_=load(idPage_.words+status::mcPb/4);
    if (!(p.enabled==status::Enables{enabled_,queues_}) ||
        !p.enabled.ready(p.engineMask,p.lane.pbdma) || !identity()) return false;
    auto &v=views_;
    v.fifo.generation=p.generation;
    v.fifo.ticket=p.ticket;
    if (id.target==channel::Target::coherent) {
        if (!p.system.valid() || p.system.instance!=id.instance || p.system.userd!=id.userd ||
            p.system.list!=p.runlist || id.channel || id.group || id.runQueue) return false;
    } else if (id.target!=channel::Target::video || p.system.any() ||
               !map(selector&~(page-1),false,v.selector) ||
               !map(aperturePage(id.instance),false,v.instance) ||
               !map(aperturePage(p.runlist),false,v.list) ||
               !map(aperturePage(id.userd),false,v.userd)) return false;
    if (!map(0x2000,false,v.fifo.global) ||
        !map(channel::fifo::slotPage(id.channel),false,v.fifo.slot) ||
        !map(status::dmaPage,true,v.dmaStatus) ||
        !map(status::copyPage,true,v.copyStatus) ||
        !map(flush::base,false,v.flushPage)) return false;
    phase_=Phase::active;
    if (!current(id,v)) return false;
    out=v;
    return true;
}

bool Card::current(const Binding &id,const Views &v) const {
    const auto &a=views_;
    if (phase_!=Phase::active || !(id==id_) || !same(v.selector,a.selector) ||
        !same(v.instance,a.instance) || !same(v.list,a.list) || !same(v.userd,a.userd) ||
        !same(v.fifo.global,a.fifo.global) || !same(v.fifo.slot,a.fifo.slot) ||
        !same(v.dmaStatus,a.dmaStatus) || !same(v.copyStatus,a.copyStatus) || !same(v.flushPage,a.flushPage) ||
        v.fifo.generation!=a.fifo.generation || v.fifo.ticket!=a.fifo.ticket || !provider())
        return false;
    for (unsigned i=0;i<count_;++i) if (!valid(maps_[i])) return false;
    return identity();
}

bool Card::observe(const Binding &id,const Views &v,Observation &out) {
    Observation next{};
    status::Sample before{};
    if (!samplePath(v,plan_.lane,id.channel,[&] { return current(id,v); },before) ||
        !lease_.synchronize(id,plan_,before,next) || !current(id,v)) return false;
    out=next;
    return true;
}

bool Card::barrier(const Binding &id,const Views &v,Barrier kind,SubmissionWindow w) {
    // Instance, list, PUT, then clear USERD, list and instance. A single
    // dirty writeback follows unbind. No global L2 invalidation or retries.
    using namespace flush;
    if (w.duration!=channel::Runlist::budgetUs || barriers_>6 ||
        kind!=(barriers_==6 ? Barrier::writeback : Barrier::framebuffer) ||
        !v.flushPage.exact(base)) return false;
    const auto target=kind==Barrier::framebuffer ? framebuffer : dirty;
    const auto other=kind==Barrier::framebuffer ? dirty : framebuffer;
    auto last=w.started;
    auto live=[&]() {
        if (!current(id,v)) return false;
        const auto now=nowUs();
        if (now<last || !w.open(now)) return false;
        last=now;
        return true;
    };
    auto *words=v.flushPage.words;
    if (!live() || load(words+other/4) || !live() || load(words+target/4) || !live())
        return false;
    words[target/4]=request;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    for (unsigned n=0;n<samples;++n) {
        if (!live()) return false;
        const auto value=state(load(words+target/4));
        if (value==flush::State::invalid || !live() || load(words+other/4)) return false;
        if (value==flush::State::empty) {
            if (!live() || load(words+target/4) || !live()) return false;
            ++barriers_;
            return true;
        }
        if (n+1<samples) IODelay(delayUs);
    }
    return false;
}

bool Card::pause(SubmissionWindow w) {
    if (!w.open(nowUs()) || !current(id_,views_)) return false;
    IODelay(5);
    return current(id_,views_) && w.open(nowUs());
}

bool Card::drop() {
    while (count_) {
        auto &m=maps_[--count_];
        // XNU clears the mapping address even on failure. A second unmap
        // cannot prove that the first one removed the kernel mapping.
        if (m.handle->unmap()!=kIOReturnSuccess) unmapFailed_=true;
        OSSafeReleaseNULL(m.handle);
        m={};
    }
    views_={};
    idPage_={};
    return !unmapFailed_;
}

bool Card::release(const Binding &id) {
    if (barriers_!=7 || !current(id,views_) || !drop() || !provider()) return false;
    phase_=Phase::released;
    return true;
}

void Card::isolate(const Binding &id) {
    phase_=Phase::isolated;
    id_=id;
    lease_.isolate(id);
}

bool Card::resetConfirmed(const Binding &id) const {
    return phase_==Phase::reset && id==id_ && !count_;
}

Card::Cleanup Card::releaseAfterReset() {
    if (phase_!=Phase::isolated || !lease_.resetConfirmed(id_)) return Cleanup::refused;
    const bool clean=drop();
    phase_=Phase::reset;
    if (!window_.releaseAfterReset()) return Cleanup::refused;
    return clean ? Cleanup::released : Cleanup::barFault;
}
}
