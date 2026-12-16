// SPDX-License-Identifier: MIT
#pragma once
#include "CopyQueue.hpp"
#include "CopyStatus.hpp"
#include "FifoPort.hpp"

namespace orchard::pascal::copy {
// One exclusive, continuously held device and VRAM lease. These are BAR0
// views, not arbitrary GPU addresses. Identical aperture page offsets must
// reuse one mapping, even when two VRAM offsets have different selectors.
struct Views {
    channel::FifoPage selector, instance, list, userd;
    channel::FifoViews fifo;
    channel::FifoPage dmaStatus, copyStatus, flushPage;
};

// Read-only. The caller owns and validates the pages across each group.
template<class Current>
bool samplePath(const Views &v,const route::Lane &lane,uint32_t channel,Current current,status::Sample &s) {
    if (channel>=4096 || lane.instance>=route::copies || lane.engine>=status::engines ||
        lane.pbdma>=status::queues || !current()) return false;
    const auto &f=v.fifo;
    s.fifoInterrupt=f.global.words[(status::fifoInterrupt%page)/4];
    s.mmuFault=f.global.words[(status::mmuFault%page)/4];
    s.dmaInterrupt=f.global.words[(status::dmaInterrupt%page)/4];
    if (!current()) return false;
    s.copyInterrupt=v.copyStatus.words[(status::interrupt(lane.instance)%page)/4];
    if (!current()) return false;
    s.engineState=f.global.words[(status::engine(lane.engine)%page)/4];
    s.dmaState=v.dmaStatus.words[(status::dma(lane.pbdma)%page)/4];
    s.binding=f.slot.words[(channel*8%page)/4];
    return current();
}

struct Observation {
    uint64_t generation, ticket, ordinal;
    route::Lane lane;
    bool exclusive, faultFree, idle;
};
enum class Barrier { framebuffer, writeback };

// A board implementation must exclude ALL other PRAMIN and FIFO users,
// hold power, prove the reserved extent is private and pin uncached pages.
// No callback may re-enter. Card owns the private IOKit implementation.
class Device {
public:
    virtual uint64_t nowUs() const=0;
    virtual bool reserve(const channel::Binding &,const Placement &,Views &)=0;
    virtual bool current(const channel::Binding &,const Views &) const=0;
    virtual bool barrier(const channel::Binding &,const Views &,Barrier,SubmissionWindow)=0;
    // Flush posted writes and synchronize framebuffer caches. Observe the
    // dedicated engine, its queue and fault state, not just the GET cursor.
    virtual bool observe(const channel::Binding &,const Views &,Observation &)=0;
    virtual bool pause(SubmissionWindow)=0;
    virtual bool release(const channel::Binding &)=0;
    virtual void isolate(const channel::Binding &)=0;
    virtual bool resetConfirmed(const channel::Binding &) const=0;
protected:
    ~Device()=default;
};

// Off-stack, not mapped for DMA. Keep it and the owner alive until either
// retirement or independent reset has been confirmed.
struct Readbacks { uint8_t instance[page],list[page]; };

class Window final : private Owner, private channel::FifoOwner {
public:
    Window(Memory &m,Hold h,Device &d,Readbacks &r)
        :memory_(m),hold_(h),device_(d),copies_(r),fifo_(*this),queue_(m,h,*this,fifo_) {}
    Window(const Window &)=delete;
    Window &operator=(const Window &)=delete;
    Outcome run() { return queue_.run(); }
    bool releaseAfterReset() { return queue_.releaseAfterReset(); }
private:
    friend class Card;
    bool separate(const volatile void *,size_t) const;
    bool acceptsPage(const volatile void *,const void *,size_t) const;
    using Binding=channel::Binding;
    using Block=channel::UserdBlock;
    using Fifo=channel::FifoViews;
    enum class Phase { fresh, staging, staged, mapped, checked, publishing, submitted, drained, released, isolated };
    uint64_t nowUs() const override { return device_.nowUs(); }
    bool stage(const Binding &,const Placement &,Controls,SubmissionWindow,InstanceReadback &) override;
    bool acquire(const Binding &,Block &) override;
    bool current(const Binding &,const Block &) const override;
    bool beforePut(const Binding &,const Block &,SubmissionWindow) override;
    bool awaitIdle(const Binding &,const route::Lane &,SubmissionWindow) override;
    bool drainDeviceWrites(const Binding &,const Block &) override;
    bool revoke(const Binding &) override;
    void isolate(const Binding &) override;
    bool resetConfirmed(const Binding &) const override;

    bool inspect(const Binding &,Fifo &,channel::ScheduleReadback &) override;
    bool current(const Binding &,const Fifo &) const override;
    bool drain(const Binding &,const Fifo &,bool &) override;
    bool pause(SubmissionWindow) override;

    bool validViews() const;
    bool coherent() const { return id_.target==channel::Target::coherent; }
    bool selected() const;
    bool timely(SubmissionWindow) const;
    bool observe(bool &);
    bool scheduler(bool bound) const;
    bool stopped(SubmissionWindow);
    bool select(uint32_t,SubmissionWindow);
    enum class Region { instance, list, userd };
    enum class Access { checkZero, stage, snapshot, clear };
    bool visit(Region,Access,SubmissionWindow);
    bool fail() const { lost_=true; return false; }
    Memory &memory_;
    Hold hold_;
    Device &device_;
    Readbacks &copies_;
    channel::FifoPort fifo_;
    Queue queue_;
    Phase phase_=Phase::fresh;
    Views views_{};
    Binding id_{};
    Block block_{};
    channel::ScheduleReadback schedule_{};
    uint64_t ordinal_=0;
    uint32_t selector_=0;
    mutable uint64_t last_=0;
    mutable bool lost_=false;
};
}
