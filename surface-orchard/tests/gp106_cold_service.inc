// SPDX-License-Identifier: MIT
// Inside job_fixture. Exercise the virtual IOService entry points on
// separate objects so no subscription or job is shared between cases.
static void serviceRefusals(Input &x,ColdRig &r,JobGrant &g) {
    enum Fault { beforeWill,beforeDid,beforeStop,beforeTerminate,refused,inlineWill,
                 inlineEnd,racingEnd,different,stopAfterWill,endAfterDid,endAfterClaim,
                 earlyWithdrawal,uncertainWithdrawal,last };
    auto &a=x.allocation;
    auto &d=a.device;
    auto &pci=d.pci;
    const auto epoch=x.epoch;
    assert(epoch && !pci.subscriber && !pci.client && !pci.command);
    for (unsigned i=0;i<last;++i) {
        OrchardGP106ColdService owner;
        IOService *sink=&owner;
        owner.entry=d.owner.entry;
        owner.loop=&r.p.loop;
        owner.provider=&pci;
        Allocation b{{pci,owner,d.mapper,d.binding,d.epoch},a.hold,a.selection,a.base,
                     a.command,a.instance,a.ready,a.reset,a.lead};
        JobGrant trial{g.origin,b,g.copy,g.route,g.lead,g.target,g.firmware,g.controls};
        WatchJob job(trial,r.p.loop,r.p.gate,r.serial,pci.bar,x.memory,x.read);
        WatchJob second(trial,r.p.loop,r.p.gate,r.serial,pci.bar,x.memory,x.read);
        x.epoch=0;
        auto will=[&] {
            assert(sink->powerStateWillChangeTo(fullOn,2,i==different ? &d.owner : &pci)==kIOPMAckImplied);
        };
        auto did=[&] { assert(sink->powerStateDidChangeTo(fullOn,2,&pci)==kIOPMAckImplied); };
        auto end=[&] { assert(sink->willTerminate(&pci,0)); };
        if (i==beforeWill) will();
        if (i==beforeDid) did();
        if (i==beforeStop) sink->stop(&pci);
        if (i==beforeTerminate) end();
        pci.interestResult=i==refused ? 0 : kIOPMDeviceUsable;
        if (i==inlineWill) pci.duringInterest=[](void *,IOService *s,IOPCIDevice *p) {
            assert(s->powerStateWillChangeTo(fullOn,2,p)==kIOPMAckImplied);
        };
        if (i==inlineEnd) pci.duringInterest=[](void *,IOService *s,IOPCIDevice *p) {
            assert(s->willTerminate(p,0));
        };
        if (i==racingEnd) {
            std::atomic<bool> ready{false};
            std::thread event([&] {
                while (!ready.load()) std::this_thread::yield();
                end();
            });
            ready.store(true);
            const bool enrolled=owner.enroll(job);
            event.join();
            assert(!enrolled || pci.subscriber==sink);
        } else {
            assert(owner.enroll(job)==(i>racingEnd));
            assert(bool(pci.subscriber)==(i>=inlineWill));
        }
        pci.duringInterest=nullptr;
        assert(!owner.withdraw(second) && !owner.enroll(second));
        if (i<earlyWithdrawal) {
            will();
            if (i==stopAfterWill) sink->stop(&pci);
            did();
            const bool seen=i==endAfterDid || i==endAfterClaim;
            assert(job.observedWake()==seen);
            if (i==endAfterClaim) assert(job.claimWake(sink));
            if (seen) end();
        }
        const bool subscribed=pci.subscriber;
        pci.removeResult=i==uncertainWithdrawal ? -1 : kIOReturnSuccess;
        if (i>=earlyWithdrawal) {
            r.p.loop.on=true;
            assert(!owner.withdraw(job));
            r.p.loop.on=false;
            assert(owner.withdraw(job)==(i==earlyWithdrawal));
        }
        assert(!job.observedWake() && !job.claimWake(sink));
        x.epoch=epoch;
        assert(job.openAndRun(x.tag).custody==(i>=earlyWithdrawal ? Custody::busy : Custody::unopened));
        if (i<earlyWithdrawal) assert(owner.withdraw(job)==subscribed);
        will();
        did();
        assert(!owner.withdraw(job) && !owner.enroll(job) && !owner.enroll(second));
        assert(owner.stops==unsigned(i==beforeStop || i==stopAfterWill));
        assert(owner.terminations==unsigned(i==beforeTerminate || i==inlineEnd || i==racingEnd ||
                                            i==endAfterDid || i==endAfterClaim));
        assert(!pci.client && !pci.command && !pci.bar.calls && !r.p.ops && r.transitions.empty());
        assert(bool(pci.subscriber)==(i==uncertainWithdrawal));
        // Discard the host stand-in; a real failed removal must stay pinned.
        pci.subscriber=nullptr;
    }
    pci.interestResult=kIOPMDeviceUsable;
    pci.removeResult=kIOReturnSuccess;
    std::printf("Cold service: %u callback and lifecycle refusals, no PCI commands. Host only.\n",unsigned(last));
}
