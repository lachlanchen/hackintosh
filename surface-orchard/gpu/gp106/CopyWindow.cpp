// SPDX-License-Identifier: MIT
#include "CopyWindow.hpp"
#include "CopyFlush.hpp"
#include "CopyStatus.hpp"
#include "Pramin.hpp"

namespace orchard::pascal::copy {
namespace {
using namespace channel::pramin;
constexpr unsigned selectorIndex=(selector%page)/4;
constexpr uint64_t budget=channel::Runlist::budgetUs;

bool same(route::Lane a,route::Lane b) {
    return a.instance==b.instance && a.engine==b.engine && a.list==b.list && a.pbdma==b.pbdma;
}
}

bool Window::separate(const volatile void *address,size_t bytes) const {
    return memory_.separate(address,bytes) && apart(address,bytes,this,sizeof(*this)) &&
        apart(address,bytes,&memory_,sizeof(memory_)) &&
        apart(address,bytes,&hold_.epoch,8) && apart(address,bytes,&hold_.fifoReady,8) &&
        apart(address,bytes,&hold_.ticket,8);
}

bool Window::acceptsPage(const volatile void *address,const void *owner,size_t bytes) const {
    return separate(address,page) && apart(address,page,&copies_,sizeof(copies_)) &&
        apart(address,page,owner,bytes);
}

bool Window::validViews() const {
    const auto &p=memory_.placement_;
    const auto &v=views_;
    const auto &f=v.fifo;
    if (coherent()) {
        if (!memory_.directControls(hold_) || id_.instance!=p.system.instance ||
            id_.userd!=p.system.userd || p.runlist!=p.system.list) return false;
    } else if (id_.target!=channel::Target::video || p.system.any() ||
               !v.selector.exact(selector&~(page-1)) || !v.instance.exact(aperturePage(id_.instance)) ||
               !v.list.exact(aperturePage(p.runlist)) || !v.userd.exact(aperturePage(id_.userd))) return false;
    if (!f.global.exact(0x2000) || !f.slot.exact(channel::fifo::slotPage(id_.channel)) ||
        !v.dmaStatus.exact(status::dmaPage) || !v.copyStatus.exact(status::copyPage) ||
        !v.flushPage.exact(flush::base) ||
        p.lane.engine>=status::engines || p.lane.pbdma>=status::queues || p.lane.instance>=route::copies ||
        f.generation!=p.generation || f.ticket!=p.ticket) return false;
    if (!separate(&copies_,sizeof(copies_))) return false;
    const channel::FifoPage views[]={v.selector,v.instance,v.list,v.userd,f.global,f.slot,
                                    v.dmaStatus,v.copyStatus,v.flushPage};
    const unsigned first=coherent()?4:0;
    for (unsigned i=0;i<first;++i)
        if (views[i].words || views[i].length || views[i].barOffset) return false;
    for (unsigned i=first;i<sizeof(views)/sizeof(*views);++i) {
        if (!separate(views[i].words,page) || !apart(views[i].words,page,&copies_,sizeof(copies_))) return false;
        for (unsigned j=first;j<i;++j)
            if ((views[i].barOffset==views[j].barOffset)!=(views[i].words==views[j].words)) return false;
    }
    return true;
}

bool Window::selected() const {
    if (lost_ || phase_==Phase::fresh || phase_==Phase::released || phase_==Phase::isolated ||
        !memory_.current(hold_) || !device_.current(id_,views_)) return fail();
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const auto actual=coherent()?0u:views_.selector.words[selectorIndex];
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const auto now=nowUs();
    if (actual!=selector_ || now<last_ || !memory_.current(hold_)) return fail();
    last_=now;
    return true;
}

bool Window::timely(SubmissionWindow w) const {
    return (w.duration==budget && selected() && w.open(last_)) || fail();
}

bool Window::observe(bool &idle) {
    Observation o{};
    const auto &p=memory_.placement_;
    if (!selected() || !device_.observe(id_,views_,o) || !selected() ||
        o.generation!=p.generation || o.ticket!=p.ticket || o.ordinal<=ordinal_ ||
        !same(o.lane,p.lane) || !o.exclusive || !o.faultFree) return fail();
    // The owner still has to drain writes and prove exclusivity. Independently
    // require two stable status samples; these words never establish ownership.
    auto sample=[&](status::Sample &s) {
        return samplePath(views_,p.lane,id_.channel,[this] { return selected(); },s);
    };
    status::Sample first{},second{};
    static_assert(sizeof(first)==7*sizeof(uint32_t));
    if (!sample(first) || !sample(second) || __builtin_memcmp(&first,&second,sizeof(first))) return fail();
    const auto checked=status::inspect(first,id_.channel,id_.group,id_.bindWord());
    if (checked==status::Result::reject) return fail();
    ordinal_=o.ordinal;
    idle=o.idle && checked==status::Result::idle;
    return true;
}

bool Window::scheduler(bool bound) const {
    namespace fifo=channel::fifo;
    const auto &f=views_.fifo;
    const auto expected=bound ? id_.bindWord() : 0u;
    const auto list=memory_.placement_.lane.list;
    const auto slot=(fifo::slot(id_.channel)%page)/4;
    if (!selected() || list>=fifo::lists || f.slot.words[slot]!=expected ||
        !selected() || !fifo::channelState(f.slot.words[slot+1],bound) ||
        !selected() || !fifo::complete(f.global.words[(fifo::status(list)-fifo::global)/4]) ||
        !selected() || !fifo::complete(f.global.words[(fifo::preempt-fifo::global)/4])) return fail();
    return selected();
}

bool Window::stopped(SubmissionWindow w) {
    bool idle=false;
    if (!timely(w) || !observe(idle) || !idle || !timely(w)) return fail();
    // No PRAMIN switch or staging access until the channel is unbound.
    return scheduler(false) && timely(w);
}

bool Window::select(uint32_t target,SubmissionWindow w) {
    if (coherent() || !stopped(w)) return false;
    if (selector_==target) return true;
    views_.selector.words[selectorIndex]=target;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    selector_=target;
    return stopped(w);
}

// No address, length, control word or command is supplied by a caller.
// At most a cache line between ownership checks. Only the selected USERD
// may be touched, not the seven adjacent blocks on its aperture page.
bool Window::visit(Region r,Access a,SubmissionWindow w) {
    const auto &p=memory_.placement_;
    const auto &image=*memory_.image_;
    const bool ram=r==Region::instance, list=r==Region::list;
    const uint64_t address=ram?id_.instance:list?p.runlist:id_.userd;
    const auto view=ram?views_.instance:list?views_.list:views_.userd;
    const auto words=coherent()?memory_.controls_.words(ram?0:list?2:1):view.words+(address%page)/4;
    const uint8_t *src=ram?image.instance:image.runlist;
    auto dst=ram?copies_.instance:copies_.list;
    const bool writing=a==Access::stage || a==Access::clear;
    // Do not erase evidence in guard space. Read all unassigned USERD
    // blocks on our private page, but never write more than block zero.
    const unsigned bytes=ram || (coherent() && !writing) ? page :
        list?(writing?sizeof(image.runlist):page):channel::userdBytes;
    if (!words || (!ram && !list && (a==Access::stage || a==Access::snapshot)) ||
        !(coherent()?stopped(w):select(window(address),w))) return fail();
    for (unsigned off=0;off<bytes;off+=4) {
        if (!(off%64) && !timely(w)) return false;
        if (writing) {
            uint32_t value=0;
            if (a==Access::stage) __builtin_memcpy(&value,src+off,4);
            words[off/4]=value;
        } else {
            const uint32_t value=words[off/4];
            if (a==Access::snapshot) __builtin_memcpy(dst+off,&value,4);
            else if (value) return fail();
        }
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (writing && (!timely(w) || !device_.barrier(id_,views_,Barrier::framebuffer,w)))
        return fail();
    const auto before=ordinal_;
    if (!stopped(w)) return false;
    if (list && a==Access::snapshot) {
        const auto reading=[&](uint64_t ordinal) {
            return channel::RunlistReading{p.generation,p.ticket,ordinal,p.runlist,p.lane.list,1,true,true};
        };
        schedule_={reading(before),reading(ordinal_),copies_.list,page};
    }
    return true;
}

bool Window::stage(const Binding &id,const Placement &p,Controls c,SubmissionWindow w,InstanceReadback &out) {
    if (phase_!=Phase::fresh || &p!=&memory_.placement_ || !memory_.pinned_ ||
        !memory_.current(hold_) || !memory_.image_ || !w.open(nowUs())) return false;
    const auto &image=*memory_.image_;
    if (!(id==memory_.binding()) || &c.instance!=&image.instance || &c.userd!=&image.userd ||
        &c.runlist!=&image.runlist) return false;
    id_=id;
    phase_=Phase::staging;
    ordinal_=p.ordinal;
    if (!device_.reserve(id_,p,views_) || !validViews() || !stopped(w)) return fail();
    // A grant is required even for zero-filled memory. Refuse unexpected
    // contents before writing either image, then read both AFTER both writes.
    if (!visit(Region::instance,Access::checkZero,w) || !visit(Region::list,Access::checkZero,w) ||
        !visit(Region::userd,Access::checkZero,w) || !visit(Region::instance,Access::stage,w) ||
        !visit(Region::list,Access::stage,w) || !visit(Region::instance,Access::snapshot,w) ||
        !visit(Region::list,Access::snapshot,w) || !visit(Region::userd,Access::checkZero,w)) return fail();
    out={p.generation,p.ticket,id.instance,copies_.instance,page};
    block_={coherent()?memory_.hostUserd():views_.userd.words+(id.userd%page)/4,
            channel::userdBytes,id.userd,id.generation,p.ticket};
    phase_=Phase::staged;
    return timely(w);
}

bool Window::acquire(const Binding &id,Block &block) {
    if (phase_!=Phase::staged || !(id==id_)) return fail();
    phase_=Phase::mapped;
    if (!current(id,block_)) return false;
    block=block_;
    return true;
}

bool Window::current(const Binding &id,const Block &block) const {
    return (phase_>=Phase::mapped && phase_<=Phase::drained && id==id_ &&
            block.valid(id) && block.words==block_.words && block.ticket==block_.ticket &&
            (coherent()?(!selector_ && block.words==memory_.hostUserd()):selector_==window(id.userd)) &&
            selected() &&
            (phase_!=Phase::publishing || scheduler(true))) || fail();
}

bool Window::inspect(const Binding &id,Fifo &views,channel::ScheduleReadback &list) {
    if (phase_!=Phase::mapped || !current(id,block_)) return fail();
    phase_=Phase::checked;
    views=views_.fifo;
    list=schedule_;
    return true;
}

bool Window::current(const Binding &id,const Fifo &v) const {
    const auto &f=views_.fifo;
    return (phase_>=Phase::checked && v.generation==f.generation && v.ticket==f.ticket &&
            v.global.exact(f.global.barOffset) && v.slot.exact(f.slot.barOffset) &&
            v.global.words==f.global.words && v.slot.words==f.slot.words && current(id,block_)) || fail();
}

bool Window::drain(const Binding &id,const Fifo &v,bool &idle) {
    return current(id,v) && observe(idle) && current(id,v);
}

bool Window::pause(SubmissionWindow w) {
    return (timely(w) && device_.pause(w) && timely(w)) || fail();
}

bool Window::beforePut(const Binding &id,const Block &b,SubmissionWindow w) {
    bool idle=false;
    if (phase_!=Phase::checked || !current(id,b) || !timely(w) ||
        !observe(idle) || !idle || !scheduler(true) ||
        (coherent() && !memory_.directControls(hold_)) || !timely(w)) return fail();
    phase_=Phase::publishing;
    return true;
}

bool Window::awaitIdle(const Binding &id,const route::Lane &lane,SubmissionWindow w) {
    if (phase_!=Phase::publishing || !same(lane,memory_.placement_.lane) || !current(id,block_)) return fail();
    if (!timely(w) || !device_.barrier(id_,views_,Barrier::framebuffer,w) || !timely(w))
        return fail();
    phase_=Phase::submitted;
    uint32_t prior=0;
    for (unsigned i=0;i<=channel::Runlist::maxWaits;++i) {
        bool idle=false;
        if (!timely(w) || !observe(idle) || !scheduler(true) || !timely(w)) return fail();
        const auto get=block_.words[channel::gpGet/4];
        if (get<prior || get>2 || block_.words[channel::gpPut/4]!=2 || !timely(w)) return fail();
        if (idle && get==2) return true;
        prior=get;
        if (i==channel::Runlist::maxWaits || !pause(w)) return fail();
    }
    return fail();
}

bool Window::drainDeviceWrites(const Binding &id,const Block &b) {
    bool idle=false;
    if (phase_!=Phase::submitted || !current(id,b) || !observe(idle) || !idle ||
        !scheduler(true) || !current(id,b))
        return fail();
    phase_=Phase::drained;
    return true;
}

bool Window::revoke(const Binding &id) {
    const SubmissionWindow w{nowUs(),budget};
    if (phase_!=Phase::drained || !current(id,block_) || !stopped(w) ||
        (coherent() && !memory_.directControls(hold_)) ||
        !visit(Region::userd,Access::clear,w) || !visit(Region::list,Access::clear,w) ||
        !visit(Region::instance,Access::clear,w) || !stopped(w) ||
        !device_.barrier(id_,views_,Barrier::writeback,w) || !stopped(w) ||
        !visit(Region::userd,Access::checkZero,w) ||
        !visit(Region::list,Access::checkZero,w) || !visit(Region::instance,Access::checkZero,w) ||
        !(coherent()?stopped(w):select(0,w)) || !device_.release(id)) return fail();
    phase_=Phase::released;
    block_={};
    views_={};
    __builtin_memset(&copies_,0,sizeof(copies_));
    return true;
}

void Window::isolate(const Binding &id) {
    if (phase_==Phase::released || phase_==Phase::isolated) return;
    phase_=Phase::isolated;
    id_=id;
    device_.isolate(id);
}

bool Window::resetConfirmed(const Binding &id) const {
    return phase_==Phase::isolated && id_==id && device_.resetConfirmed(id);
}
}
