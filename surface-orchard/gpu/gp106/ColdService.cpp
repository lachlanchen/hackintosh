// SPDX-License-Identifier: MIT
#include "ColdService.hpp"

#ifdef KERNEL
OSDefineMetaClassAndStructors(OrchardGP106ColdService,IOService)
#endif

void OrchardGP106ColdService::cancel() {
    // Pair the two SC operations with enroll. Either the enrolling
    // worker sees the end, or this notification sees the original job.
    if (__atomic_exchange_n(&ended_,true,__ATOMIC_SEQ_CST)) return;
    if (auto *job=binding()) job->invalidate();
}

bool OrchardGP106ColdService::enroll(Job &job) {
    if (ended() || !job.offGate(this) || !job.watchOwner(this,getProvider())) return false;
    Job *empty=nullptr;
    if (!__atomic_compare_exchange_n(&binding_,&empty,&job,false,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST))
        return false;
    if (!ended() && job.registerWatch(this) && !ended()) return true;
    // Termination can win before the job was published.
    job.invalidate();
    cancel();
    return false;
}

bool OrchardGP106ColdService::withdraw(Job &job) {
    if (binding()!=&job || !job.offGate(this)) return false;
    // Do not revoke the bounded cleanup window of an active job.
    if (!job.removeWatch(this)) return false;
    cancel();
    return true;
}

IOReturn OrchardGP106ColdService::powerStateWillChangeTo(IOPMPowerFlags flags,
                                                        unsigned long index,IOService *source) {
    Job *job=binding();
    if (!job || ended()) cancel();
    else {
        const unsigned wait=job->watchWill(this,flags,index,source);
        if (wait) return static_cast<IOReturn>(wait);
    }
    return kIOPMAckImplied;
}

IOReturn OrchardGP106ColdService::powerStateDidChangeTo(IOPMPowerFlags flags,
                                                       unsigned long index,IOService *source) {
    Job *job=binding();
    if (!job || ended()) cancel();
    else job->watchDid(this,flags,index,source);
    return kIOPMAckImplied;
}

bool OrchardGP106ColdService::willTerminate(IOService *source,IOOptionBits options) {
    cancel();
    return IOService::willTerminate(source,options);
}

void OrchardGP106ColdService::stop(IOService *source) {
    cancel();
    IOService::stop(source);
}
