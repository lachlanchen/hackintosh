// SPDX-License-Identifier: GPL-2.0-only
// All transitions run on the station work queue. An accepted Off request is
// not an Off indication: only the readback in poll() can change radioState.
void OrchardInfra::reportPower() {
    static_assert(sizeof(toggles)==12*sizeof(uint32_t));
    if (!stopped && card) card->setProperty("OrchardPowerTotals",&toggles,sizeof(toggles));
}

IOReturn OrchardInfra::power(bool on) {
    if (on) ++toggles.on;
    else ++toggles.off;
    const auto status=toggle(on);
    if (status) ++toggles.refused;
    reportPower();
    return status;
}

IOReturn OrchardInfra::toggle(bool on) {
    if (phase==Phase::power) return on==powerTarget ? kIOReturnSuccess : kIOReturnBusy;
    if (offAfterScan || offAfterLeave) {
        if (on) {
            // Once SET has been submitted it cannot be revoked. Before that,
            // a quick reversal cancels the intent, not the in-flight ioctl.
            offAfterScan=offAfterLeave=false;
            ++toggles.reversed;
        }
        return kIOReturnSuccess;
    }
    if (__atomic_load_n(&card->radioState,__ATOMIC_ACQUIRE)==int(on)) return kIOReturnSuccess;
    if (on) return phase==Phase::idle && !up ? submitPower(true) : kIOReturnBusy;
    if (phase==Phase::joining) {
        completeJoin(kIOReturnAborted);
        if (stopped || phase!=Phase::canceling) return kIOReturnNotReady;
    }
    if (phase==Phase::idle) {
        const auto rc=up ? leave() : submitPower(false);
        if (rc && rc!=kIOReturnBusy) return rc;
        if (phase==Phase::power) return kIOReturnSuccess;
    }
    // airportd can ask us to leave first, or issue Off first. A link-down
    // event can also beat the release of the MLAN disconnect request.
    const bool scan=phase==Phase::scanning;
    const auto bound=afterMS(6000);
    offDeadline=scan || (phase!=Phase::idle && deadline<bound) ? deadline : bound;
    if (mach_absolute_time()>=offDeadline) return kIOReturnTimeout;
    offAfterScan=scan;
    offAfterLeave=!scan;
    if (!schedule()) {
        offAfterScan=offAfterLeave=false;
        return kIOReturnNoResources;
    }
    if (scan) ++toggles.scans;
    else ++toggles.drains;
    return kIOReturnSuccess;
}

void OrchardInfra::drainOff() {
    if (!offAfterScan && !offAfterLeave) return;
    const bool expired=mach_absolute_time()>=offDeadline;
    if (!expired && phase!=Phase::failed) {
        if (phase!=Phase::idle) return;
        if (offAfterScan) {
            // Completing an Apple scan abort doesn't release MLAN's buffer.
            uint64_t state[4]{};
            if (!card->getMlanScanStatus(state) || state[0]!=2 ||
                (!state[1] && state[2]!=2)) return;
        }
        if (mach_absolute_time()<offDeadline) {
            const auto rc=up ? leave() : submitPower(false);
            if (rc==kIOReturnBusy) return;
            if (!rc) {
                offAfterScan=false;
                offAfterLeave=phase==Phase::leaving;
                if (!offAfterLeave) reportPower();
                return;
            }
        }
    }
    offAfterScan=offAfterLeave=false;
    if (expired || mach_absolute_time()>=offDeadline) ++toggles.expired;
    else ++toggles.failed;
    reportPower();
    availability(phase!=Phase::failed &&
        __atomic_load_n(&card->radioState,__ATOMIC_ACQUIRE)==1);
}
