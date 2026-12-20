// SPDX-License-Identifier: MIT
// One embedded job per interested service, wired until the service frees
// it. The owner serializes registration and removal off all callback gates.
// PM callbacks use only the original, immutable identities and atomics.
private:
    enum class Wake : unsigned { unused, enrolling, waiting, on, initial, confirmed, claimed, working, cancelled };
    unsigned wake_=unsigned(Wake::unused);
    enum class Interest : unsigned { absent, adding, present, removing, removed, uncertain };
    Interest interest_=Interest::absent;
    bool uncertain_=false;

    bool atWake(Wake step) const {
        return __atomic_load_n(&wake_,__ATOMIC_ACQUIRE)==unsigned(step);
    }
    bool wakeStep(Wake before,Wake after) {
        unsigned expected=unsigned(before);
        return __atomic_compare_exchange_n(&wake_,&expected,unsigned(after),false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    bool watchOwner(const IOService *owner,const IOService *source) const {
        const auto &d=provider_.reservation_.allocation_.device;
        return owner==&d.owner && source==&d.pci;
    }
    bool offGate(const IOService *owner) const {
        const auto &d=provider_.reservation_.allocation_.device;
        auto *loop=dispatch_.cold_.loop;
        return owner==&d.owner && loop && d.owner.getWorkLoop()==loop &&
               !loop->inGate() && !loop->onThread();
    }
    uint64_t powerEpoch() const {
        return __atomic_load_n(&provider_.reservation_.allocation_.device.epoch,__ATOMIC_ACQUIRE);
    }
    static Wake onPhase(IOPMPowerFlags flags,unsigned long index) {
        if (index==kIOPCIDeviceOnState) {
            if (flags==kIOPMPowerOn) return Wake::on;
            if (flags==(kIOPMPowerOn|kIOPMInitialDeviceState)) return Wake::initial;
        }
        return Wake::cancelled;
    }
    void cancelWake() {
        __atomic_store_n(&wake_,unsigned(Wake::cancelled),__ATOMIC_RELEASE);
        invalidate();
    }
    bool consumeWake() {
        return wakeStep(Wake::claimed,Wake::working) && ticket_.live() &&
               target_.generation && powerEpoch()==target_.generation;
    }
    void finishWake(const JobReport &result) {
        __atomic_store_n(&wake_,unsigned(Wake::cancelled),__ATOMIC_RELEASE);
        uncertain_=result.custody==Custody::isolated || result.custody==Custody::failed;
    }

public:
    // No earlier interest registration by this service. Do not request a
    // transition to obtain a receipt. A quiet provider simply stays closed.
    [[nodiscard]] bool registerWatch(IOService *owner) {
        if (!offGate(owner) || __atomic_load_n(&state_,__ATOMIC_ACQUIRE)!=fresh ||
            !wakeStep(Wake::unused,Wake::enrolling)) return false;
        auto &d=provider_.reservation_.allocation_.device;
        if (!ticket_.live() || powerEpoch() || d.owner.isInactive() || d.pci.isInactive() ||
            d.owner.getProvider()!=&d.pci) {
            cancelWake();
            return false;
        }
        interest_=Interest::adding;
        const auto rc=d.pci.registerInterestedDriver(owner);
        interest_=rc ? Interest::present : Interest::absent;
        // XNU queues registration. Its return is not a power receipt.
        if (rc!=kIOPMDeviceUsable || !ticket_.live() || powerEpoch() ||
            !wakeStep(Wake::enrolling,Wake::waiting)) {
            cancelWake();
            return false;
        }
        return true;
    }

    [[nodiscard]] unsigned watchWill(const IOService *owner,IOPMPowerFlags flags,
                                      unsigned long index,const IOService *source) {
        if (watchOwner(owner,source)) {
            if (wakeStep(Wake::working,Wake::cancelled)) return willChange(source);
            const auto step=onPhase(flags,index);
            if (step!=Wake::cancelled && atWake(Wake::waiting) && !powerEpoch() &&
                wakeStep(Wake::waiting,step)) return 0;
        }
        cancelWake();
        return 0;
    }

    void watchDid(const IOService *owner,IOPMPowerFlags flags,
                  unsigned long index,const IOService *source) {
        const auto step=onPhase(flags,index);
        if (step==Wake::cancelled || !watchOwner(owner,source) || !atWake(step) || powerEpoch() ||
            !wakeStep(step,Wake::confirmed)) cancelWake();
    }

    [[nodiscard]] bool observedWake() const {
        return atWake(Wake::confirmed) && ticket_.live() && !powerEpoch();
    }

    // Only the off-gate owner can consume the receipt. The board's
    // independent power epoch must still be zero until this succeeds.
    [[nodiscard]] bool claimWake(IOService *owner) {
        return offGate(owner) && observedWake() && wakeStep(Wake::confirmed,Wake::claimed);
    }

    // Never release an uncertain job here. A successful deregistration
    // still does not shorten the owning service's lifetime contract.
    [[nodiscard]] bool removeWatch(IOService *owner) {
        if (!offGate(owner) || interest_!=Interest::present) return false;
        if (claim(fresh)) {
            cancelWake();
            __atomic_store_n(&state_,spent,__ATOMIC_RELEASE);
        }
        if (__atomic_load_n(&state_,__ATOMIC_ACQUIRE)!=spent || uncertain_) return false;
        interest_=Interest::removing;
        const auto rc=provider_.reservation_.allocation_.device.pci.deRegisterInterestedDriver(owner);
        interest_=rc==kIOReturnSuccess ? Interest::removed : Interest::uncertain;
        return interest_==Interest::removed;
    }
