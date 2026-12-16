// SPDX-License-Identifier: MIT
#pragma once
#include "CopyWindow.hpp"
#include "CopyStatus.hpp"
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOMemoryDescriptor.h>

namespace orchard::pascal::copy {
// Held before construction through release or independent reset. The board
// owner alone can exclude other clients, reserve VRAM and serialize the
// global flush engine. It must also guarantee coherent host DMA. A valid
// BAR or a clear interrupt is not evidence of any of these.
class BoardLease {
public:
    virtual bool admits(const volatile void *,size_t) const=0;
    virtual bool held(const channel::Binding &,const Placement &) const=0;
    virtual bool synchronize(const channel::Binding &,const Placement &,const status::Sample &,Observation &)=0;
    virtual void isolate(const channel::Binding &)=0;
    virtual bool resetConfirmed(const channel::Binding &) const=0;
protected:
    ~BoardLease()=default;
};

// One off-stack worker, a previously qualified device and a fixed transfer.
// No arbitrary offsets, raw views, PCI writes or power controls on the API.
class Card final : private Device {
public:
    // Independent reset ends DMA, but a BAR teardown error still prevents reuse.
    enum class Cleanup { refused, released, barFault };
    Card(frame::Device d,uint32_t base,uint16_t command,BoardLease &lease,
         Memory &memory,Hold h,Readbacks &r)
        :device_(d),base_(base),command_(command),lease_(lease),hold_(h),
         window_(memory,h,*this,r) {}
    Card(const Card &)=delete;
    Card &operator=(const Card &)=delete;
    Outcome run() { return window_.run(); }
    [[nodiscard]] Cleanup releaseAfterReset();
private:
    friend class Session;
    bool commandMatches(uint64_t generation,bool lead) const;
    using Binding=channel::Binding;
    using Page=channel::FifoPage;
    struct Mapping {
        IOMemoryMap *handle;
        Page view;
        bool readOnly;
    };
    enum class Phase { fresh, reserving, active, released, isolated, reset };
    uint64_t nowUs() const override;
    bool reserve(const Binding &,const Placement &,Views &) override;
    bool current(const Binding &,const Views &) const override;
    bool barrier(const Binding &,const Views &,Barrier,SubmissionWindow) override;
    bool observe(const Binding &,const Views &,Observation &) override;
    bool pause(SubmissionWindow) override;
    bool release(const Binding &) override;
    void isolate(const Binding &) override;
    bool resetConfirmed(const Binding &) const override;
    bool tokens() const;
    bool held() const;
    bool provider() const;
    bool valid(const Mapping &) const;
    bool identity() const;
    bool map(uint64_t,bool,Page &);
    bool drop();
    frame::Device device_;
    const uint32_t base_;
    const uint16_t command_;
    BoardLease &lease_;
    Hold hold_;
    Window window_;
    IODeviceMemory *bar_=nullptr;
    Binding id_{};
    Placement plan_{};
    Phase phase_=Phase::fresh;
    bool unmapFailed_=false;
    Mapping maps_[10]{};
    unsigned count_=0;
    Page idPage_{};
    unsigned barriers_=0;
    Views views_{};
    uint32_t enabled_=0,queues_=0;
};
}
