// SPDX-License-Identifier: MIT
// Include inside job_fixture. The board owner must publish a new epoch
// after the did-change. Zero is not an authorized power generation.
using WatchJob=ColdJob<PowerBus>;
constexpr IOPMPowerFlags fullOn=kIOPMPowerOn|kIOPMInitialDeviceState;

static bool retireWatch(WatchJob &job,IOService &owner) {
#ifdef ORCHARD_COLD_SERVICE
    return static_cast<OrchardGP106ColdService &>(owner).withdraw(job);
#else
    return job.removeWatch(&owner);
#endif
}

static unsigned requestLoss(WatchJob &job,IOService &owner,IOPCIDevice &pci) {
#ifdef ORCHARD_COLD_SERVICE
    (void)job;
    return owner.powerStateWillChangeTo(0,0,&pci);
#else
    return job.watchWill(&owner,0,0,&pci);
#endif
}

static void powerUp(WatchJob &job,Input &x,ColdRig &r) {
    auto &d=x.allocation.device;
    const auto epoch=x.epoch;
    x.epoch=0;
    assert(!job.observedWake() && !job.registerWatch(nullptr));
    r.p.loop.own=true;
    assert(!job.registerWatch(&d.owner));
#ifdef ORCHARD_COLD_SERVICE
    auto &service=static_cast<OrchardGP106ColdService &>(d.owner);
    assert(!service.enroll(job));
    r.p.loop.own=false;
    assert(service.enroll(job) && d.pci.subscriber==&service && !service.enroll(job));
    const auto flags=x.opening==Opening::prior ? kIOPMPowerOn : fullOn;
    assert(d.owner.powerStateWillChangeTo(flags,2,&d.pci)==kIOPMAckImplied && !job.observedWake());
    assert(d.owner.powerStateDidChangeTo(flags,2,&d.pci)==kIOPMAckImplied);
#else
    r.p.loop.own=false;
    assert(job.registerWatch(&d.owner) && d.pci.subscriber==&d.owner && !job.observedWake());
    assert(!job.registerWatch(&d.owner));
    const auto flags=x.opening==Opening::prior ? kIOPMPowerOn : fullOn;
    assert(!job.watchWill(&d.owner,flags,2,&d.pci) && !job.observedWake());
    job.watchDid(&d.owner,flags,2,&d.pci);
#endif
    assert(job.observedWake() && !job.claimWake(nullptr));
    r.p.loop.own=true;
    assert(!job.claimWake(&d.owner));
    r.p.loop.own=false;
    assert(job.claimWake(&d.owner) && !job.claimWake(&d.owner) && !job.observedWake());
    x.epoch=epoch;
    assert(!job.observedWake() && !job.removeWatch(nullptr));
}

static void watchRefusals(Input &x,ColdRig &r,JobGrant &g) {
    enum Fault { noRegistration, early, failed, strange, reentered, noReply, onlyWill, onlyDid,
                 otherWill,otherDid,wrongSender,low,paused,future,wrongFlags,mixed,duplicateWill,duplicateDid,
                 epochWill,epochDid,raceWill,raceDid,noClaim,prematureEpoch,noEpoch,otherEpoch,
                 lateWill,retired,cancel,detachError,raceRemoval,last };
    auto &d=x.allocation.device;
    auto &pci=d.pci;
    IOService other;
    const auto epoch=x.epoch;
    assert(epoch && epoch==d.epoch && !pci.client && !pci.command);
    for (unsigned i=0;i<last;++i) {
        WatchJob job(g,r.p.loop,r.p.gate,r.serial,pci.bar,x.memory,x.read);
        x.epoch=i==early ? epoch : 0;
        pci.interestResult=i==failed ? 0 : i==strange ? kIOPMPowerOn : kIOPMDeviceUsable;
        pci.removeResult=i==detachError ? -1 : kIOReturnSuccess;
        if (i==reentered) {
            pci.watch=&job;
            pci.duringInterest=[](void *context,IOService *owner,IOPCIDevice *card) {
                auto &j=*static_cast<WatchJob *>(context);
                assert(!j.watchWill(owner,fullOn,2,card));
                j.watchDid(owner,fullOn,2,card);
            };
        }
        if (i!=noRegistration)
            assert(job.registerWatch(&d.owner)==(i>reentered));
        assert(!job.observedWake());
        pci.duringInterest=nullptr;
        pci.watch=nullptr;
        auto race=[&](auto event,auto otherEvent) {
            std::atomic<bool> ready{false};
            std::thread second([&] {
                while (!ready.load()) std::this_thread::yield();
                otherEvent();
            });
            ready.store(true);
            event();
            second.join();
        };
        auto will=[&] { assert(!job.watchWill(&d.owner,fullOn,2,&pci)); };
        auto did=[&] { job.watchDid(&d.owner,fullOn,2,&pci); };
        if (i==raceWill) race(will,will);
        else if (i!=noReply && i!=onlyDid) {
            if (i==epochWill) x.epoch=epoch;
            assert(!job.watchWill(i==wrongSender ? &other : &d.owner,
                                  i==low ? 0 : i==wrongFlags ? fullOn|8 : fullOn,
                                  i==paused ? 3 : i==future ? 4 : 2,
                                  i==otherWill ? &other : &pci));
            if (i==duplicateWill) assert(!job.watchWill(&d.owner,fullOn,2,&pci));
        }
        if (i==raceDid) race(did,did);
        else if (i!=noReply && i!=onlyWill) {
            if (i==epochDid) x.epoch=epoch;
            job.watchDid(&d.owner,i==mixed ? kIOPMPowerOn : fullOn,2,i==otherDid ? &other : &pci);
            if (i==duplicateDid) job.watchDid(&d.owner,fullOn,2,&pci);
        }
        assert(job.observedWake()==(i>=noClaim));
        if (i==prematureEpoch) x.epoch=epoch;
        if (i!=noClaim) assert(job.claimWake(&d.owner)==(i>=noEpoch));
        if (i==lateWill) assert(!job.watchWill(&d.owner,0,1,&pci));
        if (i==retired) job.invalidate();
        x.epoch=i==noEpoch ? 0 : i==otherEpoch ? epoch+1 : epoch;
        const bool subscribed=pci.subscriber;
        if (i>=cancel) {
            if (i==raceRemoval) race([&]{ assert(job.removeWatch(&d.owner)); },will);
            else assert(job.removeWatch(&d.owner)==(i==cancel));
            assert(job.openAndRun(x.tag).custody==Custody::busy);
        } else {
            assert(job.openAndRun(x.tag).custody==Custody::unopened);
            assert(job.removeWatch(&d.owner)==subscribed);
        }
        will();
        did();
        assert(!job.removeWatch(&d.owner) && !job.observedWake() && !job.registerWatch(&d.owner));
        assert(!pci.client && !pci.command && !pci.bar.calls && !r.p.ops && r.transitions.empty());
        assert(bool(pci.subscriber)==(i==detachError));
        // A failed removal retains its host fixture, never a live object.
        pci.subscriber=nullptr;
    }
    pci.interestResult=kIOPMDeviceUsable;
    pci.removeResult=kIOReturnSuccess;
    x.epoch=epoch;
    std::printf("Cold power interest: %u refusals before opening, no PCI commands. Host only.\n",unsigned(last));
}
