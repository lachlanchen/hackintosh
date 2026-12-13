// SPDX-License-Identifier: GPL-2.0-only
IOReturn OrchardInfra::handle(Request cmd,void *p) {
    if (cmd==Request::shutdown) {
        stopped=true;
        window={};
        filter={};
        if (timer) timer->cancelTimeout();
        card=nullptr;
        return kIOReturnSuccess;
    }
    if (stopped || !card || card->isCommandProhibited(0)) return kIOReturnNotReady;
    switch (cmd) {
    case Request::ready: {
        if (noticeFailed || phase==Phase::failed) return kIOReturnNotReady;
        if (published) return kIOReturnSuccess;
        published=true;
        availability(__atomic_load_n(&card->radioState,__ATOMIC_ACQUIRE)==1);
        if (noticeFailed || stopped || !card || card->isCommandProhibited(0)) {
            published=false;
            phase=Phase::failed;
            return kIOReturnNotReady;
        }
        return kIOReturnSuccess;
    }
    case Request::bss:
    case Request::channel:
    case Request::rssi:
    case Request::linked:
        if (!up) return kIOReturnNotReady;
        if (cmd==Request::linked) return kIOReturnSuccess;
        if (!p) return kIOReturnBadArgument;
        if (cmd==Request::bss) {
            static_assert(sizeof(Beacon)==0x840);
            bzero(p,sizeof(Beacon));
            memcpy(p,&target,target.bytes());
        } else if (cmd==Request::channel) {
            auto out=static_cast<apple80211_channel_data *>(p);
            out->version=APPLE80211_VERSION;
            out->channel=channelInfo(plan,target.meta.channel);
        } else {
            auto out=static_cast<apple80211_rssi_data *>(p);
            *out={};
            out->version=APPLE80211_VERSION;
            out->num_radios=1;
            out->rssi_unit=APPLE80211_UNIT_DBM;
            out->rssi[0]=out->aggregate_rssi=target.meta.rssi;
        }
        return kIOReturnSuccess;
    default: break;
    }
    if (!published || phase==Phase::failed) return kIOReturnNotReady;
    if (announcing) return kIOReturnBusy;
    if (cmd==Request::power) return p ? power(*static_cast<bool *>(p)) : kIOReturnBadArgument;
    if (__atomic_load_n(&card->radioState,__ATOMIC_ACQUIRE)!=1) return kIOReturnOffline;
    switch (cmd) {
    case Request::scan: return beginScan(p);
    case Request::join: return beginJoin(p);
    case Request::abort:
        if (phase==Phase::scanning) completeScan(kIOReturnAborted);
        return kIOReturnSuccess;
    case Request::cancel:
        if (phase==Phase::joining) {
            drain();
            notify(AirportWCL::JoinAbortComplete,nullptr,0);
        }
        return kIOReturnSuccess;
    case Request::leave: return leave();
    default: return kIOReturnUnsupported;
    }
}

static IOReturn mlanResult(unsigned status) {
    switch (status) {
    case 0: return kIOReturnSuccess;
    case 1: return kIOReturnBusy;
    case 2: return kIOReturnNotReady;
    default: return kIOReturnError;
    }
}

void OrchardInfra::availability(bool active) {
    if (active) {
        uint32_t value=1;
        notify(AirportWCL::ResetInterface,&value,sizeof(value));
    }
    AirportWCL::DriverAvailability event{};
    event.version=3;
    event.available=active;
    event.reason=active ? 0xe0821803 : 0xe0821804;
    notify(AirportWCL::DriverAvailable,&event,sizeof(event));
}

IOReturn OrchardInfra::power(bool on) {
    if (phase==Phase::power) return on==powerTarget ? kIOReturnSuccess : kIOReturnBusy;
    if (offAfterLeave) return on ? kIOReturnBusy : kIOReturnSuccess;
    if (__atomic_load_n(&card->radioState,__ATOMIC_ACQUIRE)==int(on)) return kIOReturnSuccess;
    if (phase!=Phase::idle) return kIOReturnBusy;
    if (up) {
        if (on) return kIOReturnBusy;
        const auto rc=leave();
        offAfterLeave=!rc;
        return rc;
    }
    phase=Phase::power;
    powerTarget=on;
    if (!schedule()) { phase=Phase::idle; return kIOReturnNoResources; }
    const auto limit=afterMS(4000);
    IOLockLock(card->fFirmwareLock);
    auto rc=mlanResult(MarvellW8897MlanHost::requestPower(card->fMlanContext,on));
    IOLockUnlock(card->fFirmwareLock);
    if (rc) phase=Phase::idle;
    else {
        window={};
        deadline=limit;
        __atomic_store_n(&card->radioState,-1,__ATOMIC_RELEASE);
    }
    return rc;
}

IOReturn OrchardInfra::beginScan(const void *data) {
    if (phase!=Phase::idle) return kIOReturnBusy;
    orchard::wifi::Sweep sweep{};
    if (!AirportWCL::decodeScan(data,0x1550,filter)) return kIOReturnBadArgument;
    if (!sweep.select(plan,filter)) return kIOReturnUnsupported;
    phase=Phase::scanning;
    deadline=afterMS(20000);
    if (!schedule()) { phase=Phase::idle; return kIOReturnNoResources; }
    window.begin(filter,sweep,continuousMS());
    continuingScan=sweep.preserve;
    IOLockLock(card->fFirmwareLock);
    auto rc=mlanResult(MarvellW8897MlanHost::requestScan(card->fMlanContext,nullptr,0,&sweep));
    IOLockUnlock(card->fFirmwareLock);
    if (rc) phase=Phase::idle;
    return rc;
}

bool OrchardInfra::readBeacon(unsigned index,unsigned &count) {
    IOLockLock(card->fFirmwareLock);
    bool ok=MarvellW8897MlanHost::copyBeacon(card->fMlanContext,index,scratch,count);
    IOLockUnlock(card->fFirmwareLock);
    return ok;
}

void OrchardInfra::completeScan(IOReturn rc,unsigned raw) {
    if (phase!=Phase::scanning) return;
    ++scans.finished;
    scans.continued+=continuingScan;
    scans.raw+=raw;
    if (!rc) {
        unsigned count=0;
        for (unsigned i=0;;++i) {
            if (!readBeacon(i,count)) { rc=kIOReturnError; break; }
            if (i>=count) break;
            ++scans.parsed;
            if (!plan.allowed(scratch.meta.channel) || !scratch.matches(filter)) continue;
            ++scans.matched;
            if (notify(AirportWCL::ScanResult,&scratch,static_cast<unsigned>(scratch.bytes())))
                ++scans.posted;
            else rc=kIOReturnError;
            if (stopped) return;
            if (rc) break;
        }
    }
    phase=Phase::idle;
    const bool done=notify(AirportWCL::ScanDone,&rc,sizeof(rc));
    if (stopped || !card) return;
    scans.completed+=done;
    window.valid=!rc && done;
    scans.failed+=!window.valid;
    static_assert(sizeof(scans)==9*sizeof(uint32_t));
    card->setProperty("OrchardScanTotals",&scans,sizeof(scans));
}

IOReturn OrchardInfra::beginJoin(const void *data) {
    if (phase!=Phase::idle || up) return kIOReturnBusy;
    AirportWCL::JoinRequest j{};
    // The binary session key must not survive any return path on the kernel stack.
    auto submit=[&]() -> IOReturn {
        if (!AirportWCL::decodeJoin(data,0x2cc,j)) return kIOReturnBadArgument;
        if (!window.joinable(continuousMS())) return kIOReturnNotReady;
        unsigned count=0, matches=0;
        for (unsigned i=0;;++i) {
            if (!readBeacon(i,count)) return kIOReturnNotReady;
            if (i>=count) break;
            if (memcmp(scratch.meta.bssid,j.bssid,6)) continue;
            if (++matches>1 || !plan.allowed(scratch.meta.channel) ||
                !scratch.matches(window.visible) || !scratch.selected(j))
                return kIOReturnUnsupported;
            target=scratch;
        }
        if (!matches) return kIOReturnNotFound;
        phase=Phase::joining;
        deadline=afterMS(40000);
        nextSignal=0;
        if (!schedule()) return kIOReturnNoResources;
        IOLockLock(card->fFirmwareLock);
        const auto rc=mlanResult(MarvellW8897MlanHost::requestConnect(card->fMlanContext,
            j.ssid,j.ssidLength,j.key,j.keyLength,j.bssid));
        IOLockUnlock(card->fFirmwareLock);
        if (!rc) window={};
        return rc;
    };
    const auto rc=submit();
    orchard::wifi::eraseJoin(j);
    if (rc) phase=Phase::idle;
    return rc;
}

void OrchardInfra::link(bool state) {
    if (state==up) return;
    up=state;
    AirportWCL::LinkStatusEvent event{};
    memcpy(event.bssid,target.meta.bssid,6);
    event.up=state;
    event.reason=255;
    notify(AirportWCL::LinkStatus,&event,sizeof(event));
    if (!up) {
        AirportWCL::DeauthEvent down{};
        memcpy(down.bssid,target.meta.bssid,6);
        down.disassociation=phase==Phase::leaving;
        down.reason=down.disassociation ? 3 : 1;
        notify(AirportWCL::Deauth,&down,sizeof(down));
    }
}

void OrchardInfra::completeJoin(IOReturn rc) {
    if (phase!=Phase::joining) return;
    if (!rc) {
        IOLockLock(card->fFirmwareLock);
        bool ok=MarvellW8897MlanHost::publishLink(card->fMlanContext,target.meta.bssid);
        IOLockUnlock(card->fFirmwareLock);
        if (!ok) rc=kIOReturnOffline;
    }
    if (!rc) phase=Phase::idle;
    else drain();
    AirportWCL::AssociationEvent association{};
    memcpy(association.bssid,target.meta.bssid,6);
    association.status=rc ? 1 : 0;
    association.driverStatus=rc;
    notify(AirportWCL::AssocComplete,&association,sizeof(association));
    if (!rc) {
        link(true);
        AirportWCL::FirstBeaconEvent first{};
        memcpy(first.peer.bssid,target.meta.bssid,6);
        notify(AirportWCL::FirstBeacon,&first,sizeof(first));
    }
    AirportWCL::ConnectionEvent event{};
    memcpy(event.peers[0].bssid,target.meta.bssid,6);
    event.status=association.status;
    event.peers[0].driverStatus=rc;
    notify(AirportWCL::ConnectComplete,&event,sizeof(event));
}

void OrchardInfra::drain() {
    // A submitted MLAN ioctl owns its storage until the completion callback.
    // Suppress any late success and disassociate it before allowing a new join.
    IOLockLock(card->fFirmwareLock);
    MarvellW8897MlanHost::cancelBeforeAssociation(card->fMlanContext);
    IOLockUnlock(card->fFirmwareLock);
    phase=Phase::canceling;
    deadline=afterMS(45000);
    if (!schedule()) phase=Phase::failed;
}

IOReturn OrchardInfra::leave(bool lateAssociation) {
    window={};
    if (phase==Phase::joining) {
        completeJoin(kIOReturnAborted);
        return kIOReturnSuccess;
    }
    if (phase==Phase::scanning) completeScan(kIOReturnAborted);
    if (stopped) return kIOReturnNotReady;
    if (phase==Phase::leaving || (!lateAssociation && !up)) return kIOReturnSuccess;
    const auto previous=phase;
    phase=Phase::leaving;
    if (!schedule()) { phase=previous; return kIOReturnNoResources; }
    IOLockLock(card->fFirmwareLock);
    auto rc=mlanResult(MarvellW8897MlanHost::disconnect(card->fMlanContext));
    IOLockUnlock(card->fFirmwareLock);
    if (rc) { phase=previous; return rc; }
    deadline=afterMS(6000);
    return kIOReturnSuccess;
}

bool OrchardInfra::schedule() {
    if (stopped || !timer || phase==Phase::failed) return false;
    if (phase==Phase::idle && !up) return true;
    return timer->setTimeoutMS(phase==Phase::idle ? 1000 : 50)==kIOReturnSuccess;
}

void OrchardInfra::tick(OSObject *object,IOTimerEventSource *) {
    auto self=OSDynamicCast(OrchardInfra,object);
    if (self && !self->stopped && self->card && !self->card->isCommandProhibited(0)) self->poll();
}

void OrchardInfra::poll() {
    const uint64_t now=mach_absolute_time();
    uint64_t state[4]{};
    if (phase==Phase::scanning) {
        if (!card->getMlanScanStatus(state) || (state[0]==2 && state[1])) completeScan(kIOReturnError);
        else if (state[0]==2 && state[2]==2) {
            if (state[3]>orchard::wifi::MaxSites) completeScan(kIOReturnError);
            else completeScan(kIOReturnSuccess,static_cast<unsigned>(state[3]));
        }
        else if (now>=deadline) completeScan(kIOReturnTimeout);
    }
    if (stopped) return;
    if (phase==Phase::power) {
        IOLockLock(card->fFirmwareLock);
        // The same deadline covers SET, the independent GET and consumption.
        int value=mach_absolute_time()<deadline ?
            MarvellW8897MlanHost::powerResult(card->fMlanContext) : -2;
        IOLockUnlock(card->fFirmwareLock);
        if (mach_absolute_time()>=deadline) value=-2;
        if (value==int(powerTarget)) {
            __atomic_store_n(&card->radioState,value,__ATOMIC_RELEASE);
            phase=Phase::idle;
            availability(value==1);
        } else if (value!= -1) {
            __atomic_store_n(&card->radioState,-1,__ATOMIC_RELEASE);
            phase=Phase::failed;
            availability(false);
        }
    } else if (phase!=Phase::scanning && (up || phase!=Phase::idle)) {
        if (!card->getMlanConnectStatus(state)) {
            if (phase==Phase::joining) completeJoin(kIOReturnOffline);
            if (up) link(false);
            phase=Phase::failed;
        } else if (phase==Phase::canceling) {
            if (state[3] && !state[2]) {
                auto rc=leave(true);
                if (rc && (rc!=kIOReturnBusy || now>=deadline)) phase=Phase::failed;
            } else if (!state[2] && (state[0]==0 || state[0]==12)) phase=Phase::idle;
            else if (now>=deadline) phase=Phase::failed;
        } else if (phase==Phase::leaving) {
            if (!state[3]) {
                link(false);
                phase=Phase::idle;
                if (offAfterLeave && !stopped) {
                    offAfterLeave=false;
                    const auto rc=power(false);
                    // The disconnect event can precede its ioctl completion.
                    if (rc==kIOReturnBusy && now<deadline) {
                        phase=Phase::leaving;
                        offAfterLeave=true;
                    } else if (rc) availability(true);
                }
            } else if (now>=deadline) {
                phase=up ? Phase::idle : Phase::failed;
                if (offAfterLeave) { offAfterLeave=false; availability(true); }
            }
        } else if (phase==Phase::joining && (state[0]==12 || now>=deadline)) {
            completeJoin(state[0]==12 ? kIOReturnError : kIOReturnTimeout);
        } else if (up && !state[3]) {
            link(false);
        } else if (state[0]==11 && !state[1] && !state[2] && state[3]) {
            const bool query=now>=nextSignal;
            if (query) nextSignal=afterMS(up ? 5000 : 400);
            IOLockLock(card->fFirmwareLock);
            int rssi=MarvellW8897MlanHost::beaconSignal(card->fMlanContext,query);
            IOLockUnlock(card->fFirmwareLock);
            if (rssi<0) {
                target.meta.rssi=rssi;
                if (phase==Phase::joining) completeJoin(kIOReturnSuccess);
                if (up) {
                    AirportWCL::SequoiaLqmUpdate lqm{};
                    lqm.rssiValid=1;
                    lqm.rssi=rssi;
                    notify(AirportWCL::LqmUpdate,&lqm,sizeof(lqm));
                }
            }
        }
    }
    if (!stopped && !schedule()) {
        const bool lostPower=phase==Phase::power;
        phase=Phase::failed;
        card->setProperty("OrchardStationStopped",kOSBooleanTrue);
        if (lostPower) availability(false);
    }
}
