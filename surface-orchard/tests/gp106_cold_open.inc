// SPDX-License-Identifier: MIT
// Include inside job_fixture. Stop every failure before the first
// command transition. The original Authority checks the extra retains.
static void checkOpen(Input &x,ColdRig &r,JobGrant &g) {
    using O=Opening;
    using End=orchard::PowerDrain::Exit;
    auto &d=x.allocation.device;
    auto &pci=d.pci;
    static IOService foreign;
    static IODeviceMemory replacement;
    static ColdJob<PowerBus> *subject;
    static Input *input;
    static unsigned acks;
    static decltype(pci.lifetime) saved;
    assert(!pci.client && !subject && !input);
    const auto cut=x.opening;
    if (cut==O::badTag) x.tag=0;
    if (cut==O::badClock) g.controls.block=static_cast<pp::Clock>(99);
    if (cut==O::foreign) pci.client=&foreign;
    if (cut==O::already) pci.client=&d.owner;
    if (cut==O::missingMapper) pci.parent=nullptr;
    if (cut==O::badBar) pci.bar.shift=4096;
    ColdJob<PowerBus> worker(g,r.p.loop,r.p.gate,r.serial,pci.bar,x.memory,x.read);
#ifdef ORCHARD_COLD_WATCH
    powerUp(worker,x,r);
#endif
    subject=&worker;
    input=&x;
    acks=0;
    saved=pci.lifetime;
    pci.powerAnswer=[](void *,IOService *owner) {
        const auto &dev=input->allocation.device;
        assert(!dev.pci.client && owner==&dev.owner && !dev.pci.command && dev.pci.refs==1);
        assert(input->opening==Opening::willOpen && !acks++);
        return int(kIOReturnSuccess);
    };
    pci.lifetime=[](void *context,unsigned action) {
        const auto ok=saved(context,action);
        if (action) return ok;
        auto &dev=input->allocation.device;
        auto &card=dev.pci;
        assert(!card.client && !card.command && !card.bar.calls && card.refs==1);
        assert(subject->openAndRun(input->tag).custody==Custody::busy);
        assert(subject->run(input->tag).custody==Custody::busy);
        switch (input->opening) {
            case O::rejected: return false;
            case O::willOpen:
#ifdef ORCHARD_COLD_WATCH
                assert(!subject->removeWatch(&dev.owner));
                assert(subject->watchWill(&dev.owner,0,0,&card)==orchard::PowerDrain::waitUs);
#else
                assert(subject->willChange(&card)==orchard::PowerDrain::waitUs);
#endif
                break;
            case O::dropGrant: input->ready=0; break;
            case O::replaceMapper: card.parent=nullptr; break;
            case O::lostPower: card.power=3; break;
            case O::resetEpoch: ++input->epoch; break;
            case O::changeMsi: card.capabilities[0x6a/2]^=2; break;
            case O::busyDma: card.command=4; break;
            case O::invalidated: subject->invalidate(); break;
            case O::changeBar: card.alternate=&replacement; break;
            case O::staleDomain: ++dev.mapper.entry; break;
            case O::noisy: card.status|=8; break;
            case O::firstLoss: card.loseAt=card.checks+1; break;
            case O::secondLoss: card.loseAt=card.checks+2; break;
            case O::lateBar: card.lateBar=&replacement; card.replaceAt=card.checks+2; break;
            default: std::abort();
        }
        return ok;
    };
    const auto result=worker.openAndRun(x.tag);
    const bool isolated=cut>=O::replaceMapper;
    const auto expected=isolated ? Custody::isolated :
                        cut>=O::willOpen ? Custody::programmerClosed : Custody::unopened;
    if (result.custody!=expected)
        std::fprintf(stderr,"Cold open interruption %u: expected %u received %u\n",
                     unsigned(cut),unsigned(expected),unsigned(result.custody));
    assert(result.custody==expected && !result.copied() && !pci.bar.calls &&
           !r.p.ops && r.transitions.empty() && !fixture::bus.allocations);
    assert(worker.releaseAfterReset()==Custody::busy && worker.openAndRun(x.tag).custody==Custody::busy);
    assert(acks==unsigned(cut==O::willOpen));
    if (cut==O::willOpen) assert(result.copy.drain==End::acknowledged);
#ifdef ORCHARD_COLD_WATCH
    assert(worker.removeWatch(&d.owner)==!isolated);
    assert(!worker.removeWatch(&d.owner));
#endif
    if (isolated) {
        assert(pci.client==&d.owner && pci.refs==1 && d.owner.refs==1 &&
               d.mapper.refs==2 && pci.bar.refs==1);
        // Destroy an isolated test fixture, not a supported reset operation.
        pci.bar.release();
        d.mapper.release();
        d.owner.release();
        pci.release();
    } else {
        assert(pci.client==(cut==O::already ? &d.owner : cut==O::foreign ? &foreign : nullptr));
    }
    pci.lifetime=saved;
    subject=nullptr;
    input=nullptr;
}
