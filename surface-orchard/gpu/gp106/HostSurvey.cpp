// SPDX-License-Identifier: MIT
#include "HostSurvey.hpp"
#include "DmaWalk.hpp"
#include <IOKit/IOMapper.h>

namespace orchard::pascal::copy {
bool HostSurvey::direct(IOMapper &mapper) const {
    uint64_t now[pages]{};
    if (!data_.prepared || vm::walk(*data_.command,*data_.descriptor,now)!=kIOReturnSuccess ||
        __builtin_memcmp(now,data_.io,sizeof(now)) || !controls_.check(mapper,controls_.addresses(),now))
        return false;
    // The stopped copy tolerates a bounced payload. This measurement
    // explicitly asks a narrower question: are *all* twelve pages direct?
    for (unsigned i=0;i<pages;++i) {
        IOByteCount span=0;
        const auto host=data_.descriptor->getPhysicalSegment(i*page,&span,kIOMemoryMapperNone);
        if (host!=controls_.data_[i] || span<page || span>(pages-i)*page) return false;
    }
    return true;
}

IOReturn HostSurvey::validate(IOMapper &mapper,Current current,void *ctx,const char *&stage) {
    auto live=[&]() {
        if (current && ctx && current(ctx)) return true;
        stage="lease-lost";
        return false;
    };
    if (!live()) return kIOReturnNotReady;
    stage="control-map";
    auto rc=controls_.prepare(mapper);
    if (rc!=kIOReturnSuccess) return rc;
    if (!live()) return kIOReturnNotReady;
    stage="payload-allocate";
    rc=data_.reserve(mapper,controls_,true);
    if (rc!=kIOReturnSuccess) return rc;
    if (!live()) return kIOReturnNotReady;
    stage="payload-map";
    rc=data_.map(mapper,controls_);
    if (rc!=kIOReturnSuccess) return rc;
    if (!live()) return kIOReturnNotReady;
    stage="initial-translation";
    if (!direct(mapper)) return kIOReturnIOError;
    if (!live()) return kIOReturnNotReady;
    // Both ranges stay zero. In particular there is no runlist entry,
    // page table, GPU method, or write to a device register.
    stage="synchronization";
    rc=data_.command->synchronize(kIODirectionOut);
    if (rc!=kIOReturnSuccess || !live()) return rc ? rc : kIOReturnNotReady;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    rc=data_.command->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess || !live()) return rc ? rc : kIOReturnNotReady;
    rc=controls_.cmd_->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess || !live()) return rc ? rc : kIOReturnNotReady;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    stage="final-translation";
    if (!direct(mapper)) return kIOReturnIOError;
    auto zero=[](const volatile uint8_t *p,unsigned n) {
        if (!p) return false;
        for (unsigned i=0;i<n;++i) if (p[i]) return false;
        return true;
    };
    stage="storage-changed";
    if (!zero(controls_.base_,controls_.bytes) ||
        !zero(static_cast<const uint8_t *>(data_.descriptor->getBytesNoCopy()),sizeof(Data)))
        return kIOReturnIOError;
    return live() ? kIOReturnSuccess : kIOReturnNotReady;
}

HostSurvey::Report HostSurvey::exercise(IOMapper &mapper,Current current,void *ctx) {
    HostSurvey survey;
    Report r{"not-run",kIOReturnNotReady,kIOReturnSuccess};
    r.status=survey.validate(mapper,current,ctx,r.stage);
    // Always attempt both cleanups. A failed release wins over success
    // and the caller must retire, never retry in the same epoch.
    r.cleanup=survey.data_.discard();
    const auto controls=survey.controls_.discard();
    if (r.cleanup==kIOReturnSuccess) r.cleanup=controls;
    if (r.cleanup!=kIOReturnSuccess) r.stage="release-unconfirmed";
    else if (r.status==kIOReturnSuccess) {
        if (!current(ctx)) {
            r.status=kIOReturnNotReady;
            r.stage="lease-lost";
        } else r.stage="twelve-direct-and-released";
    }
    return r;
}
}
