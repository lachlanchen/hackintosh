// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_PMU_ROUTES) || !defined(ORCHARD_PMU_POST) || defined(ORCHARD_COPY_CARD)
#error "Private post-initialization route survey only"
#endif
#include "FrameProbe.hpp"
#include "FifoRegisters.hpp"

namespace orchard::pascal::pmu {
// Evidence for an independent scheduler, never a reservation. Keep both
// complete readings in the wired worker, not on the kernel stack.
struct Candidates {
    uint64_t generation,ordinal;
    uint32_t present,dedicated,candidates;
    route::Assignment lanes[route::copies];
};

class PostRoutes final {
    template<class> friend class Decode;
    template<class> friend class Poll;
    frame::RouteProbe reader_;
    frame::RouteEvidence data_{};
    Candidates observed_{};
    const uint64_t *fifo_=nullptr;
    const frame::Survey *output_=nullptr;
    uint64_t generation_=0;
    bool published_=false;

    bool current() const {
        return !fifo_ || __atomic_load_n(fifo_,__ATOMIC_ACQUIRE)==generation_;
    }
    bool separate(uintptr_t address,size_t n) const {
        auto apart=[&](const void *p,size_t bytes) {
            const auto v=reinterpret_cast<uintptr_t>(p);
            return !v || (v<address ? address-v>=bytes : v-address>=n);
        };
        return address && n && address<=UINTPTR_MAX-n &&
               apart(fifo_,sizeof(*fifo_)) && apart(output_,sizeof(*output_));
    }
    bool bind(const uint64_t *ready,frame::Survey &out,frame::Lease lease) {
        // Even a survey with no queue grant must keep the caller's
        // output separate from inputs and all temporary mappings.
        if (ready && (lease.previous>UINT64_MAX-4 || lease.command!=0x402 || !lease.generation ||
                      reinterpret_cast<uintptr_t>(ready)%alignof(uint64_t))) return false;
        generation_=lease.generation;
        fifo_=ready;
        if (!separate(reinterpret_cast<uintptr_t>(&out),sizeof(out))) return false;
        output_=&out;
        return true;
    }
    bool observe(frame::Device device,frame::Lease lease,const frame::Survey &measured) {
        if (!fifo_) return true;
        if (!current() || lease.generation!=generation_) return false;
        const auto &p=measured.post;
        const copy::status::Enables enabled{p.mc,p.pb};
        if (measured.state!=frame::Observation::Complete || !enabled.valid()) return true;
        if (!device.fence || device.fence->expectedMarker()!=p.posted ||
            p.ordinal!=lease.previous+2 || p.base!=lease.base || p.generation!=generation_ ||
            p.boot0!=measured.size.second.boot0 || p.sizeWord!=measured.size.second.sizeWord)
            return false;
        lease.previous=p.ordinal;
        auto prior=measured.size;
        prior.posted=p.posted;
        prior.enabled=enabled;
        if (!reader_.take(device,lease,*fifo_,prior,data_) || !current() ||
            __builtin_memcmp(data_.second.device,p.devices,sizeof(p.devices)) ||
            data_.routes.present!=measured.present || data_.routes.generation!=generation_ ||
            data_.routes.ordinal!=p.ordinal+2) return false;
        observed_.generation=generation_;
        observed_.ordinal=data_.routes.ordinal;
        observed_.present=data_.routes.present;
        observed_.dedicated=data_.routes.dedicated;
        for (unsigned i=0;i<route::copies;++i) {
            route::Assignment a{};
            if (!(measured.unshared&(1u<<i)) ||
                !route::dedicatedAssignment(data_.first,data_.second,i,a) ||
                a.lane.engine>=copy::status::engines || a.lane.list>=channel::fifo::lists ||
                a.channels>channel::fifo::channels || !enabled.ready(a.domains.reset,a.lane.pbdma))
                continue;
            observed_.lanes[i]=a;
            observed_.candidates|=1u<<i;
        }
        return device.fence->intact() && current();
    }
    void publish() {
        if (observed_.generation && current())
            __atomic_store_n(&published_,true,__ATOMIC_RELEASE);
    }
    const Candidates *report() const {
        // A completed observation can outlive the lease. Never dereference
        // the external grant here, or treat a report as current authority.
        return __atomic_load_n(&published_,__ATOMIC_ACQUIRE) ? &observed_ : nullptr;
    }
};
}
