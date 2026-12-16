// SPDX-License-Identifier: MIT
#include "CopyCard.hpp"
#include "CopyStatus.hpp"
#include "Pramin.hpp"
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <mach/task.h>

namespace orchard::pascal::copy {
namespace {
constexpr uint32_t barBytes=16u<<20;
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

bool Card::held() const {
    return (phase_==Phase::reserving || phase_==Phase::active) &&
        __atomic_load_n(&hold_.epoch,__ATOMIC_ACQUIRE)==id_.generation &&
        __atomic_load_n(&hold_.fifoReady,__ATOMIC_ACQUIRE)==id_.generation &&
        __atomic_load_n(&hold_.ticket,__ATOMIC_ACQUIRE)==plan_.ticket &&
        lease_.held(id_,plan_);
}

bool Card::provider() const {
    if (!held() || !bar_) return false;
    auto *borrowed=bar_;
    const auto c=frame::barState(device_,id_.generation,base_,borrowed);
    return c.card && !c.power && c.command==command_ && borrowed==bar_ && held();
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
    return held() && load(idPage_.words)==0x136000a1 && held() &&
        load(idPage_.words+0x200/4)==enabled_ && held();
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
    if (!valid(m) || !provider()) return false;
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
    const auto c=frame::barState(device_,id_.generation,base_,bar_);
    if (!c.card || c.power || c.command!=command_ || !map(0,true,idPage_) ||
        !held() || load(idPage_.words)!=0x136000a1 || !held()) return false;
    enabled_=load(idPage_.words+0x200/4);
    if (!(enabled_&0x100) || enabled_==UINT32_MAX || !identity()) return false;
    auto &v=views_;
    v.fifo.generation=p.generation;
    v.fifo.ticket=p.ticket;
    if (!map(selector&~(page-1),false,v.selector) ||
        !map(aperturePage(id.instance),false,v.instance) ||
        !map(aperturePage(p.runlist),false,v.list) ||
        !map(aperturePage(id.userd),false,v.userd) ||
        !map(0x2000,false,v.fifo.global) ||
        !map(0x800000+(id.channel*8/page)*page,false,v.fifo.slot) ||
        !map(status::dmaPage,true,v.dmaStatus) ||
        !map(status::copyPage,true,v.copyStatus)) return false;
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
        !same(v.dmaStatus,a.dmaStatus) || !same(v.copyStatus,a.copyStatus) ||
        v.fifo.generation!=a.fifo.generation || v.fifo.ticket!=a.fifo.ticket || !provider())
        return false;
    for (unsigned i=0;i<count_;++i) if (!valid(maps_[i])) return false;
    return identity();
}

bool Card::observe(const Binding &id,const Views &v,Observation &out) {
    Observation next{};
    if (!current(id,v) || !lease_.synchronize(id,plan_,next) || !current(id,v)) return false;
    out=next;
    return true;
}

bool Card::pause(SubmissionWindow w) {
    if (!w.open(nowUs()) || !current(id_,views_)) return false;
    IODelay(5);
    return current(id_,views_) && w.open(nowUs());
}

bool Card::drop() {
    bool ok=true;
    while (count_) {
        auto &m=maps_[--count_];
        if (m.handle->unmap()!=kIOReturnSuccess) ok=false;
        OSSafeReleaseNULL(m.handle);
        m={};
    }
    views_={};
    idPage_={};
    return ok;
}

bool Card::release(const Binding &id) {
    if (!current(id,views_) || !drop() || !provider()) return false;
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

bool Card::releaseAfterReset() {
    if (phase_!=Phase::isolated || !lease_.resetConfirmed(id_)) return false;
    const auto ok=drop();
    phase_=Phase::reset;
    return window_.releaseAfterReset() && ok;
}
}
