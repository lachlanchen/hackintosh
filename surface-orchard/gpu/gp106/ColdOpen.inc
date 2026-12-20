// SPDX-License-Identifier: MIT
// Private ColdJob members. The service supplies the exclusive board lease
// and retained objects. Never use isOpen() as a substitute for that lease.
private:
    bool unchangedOwner(bool opened) const {
        const auto &r=provider_.reservation_;
        const auto &d=r.allocation_.device;
        auto *loop=dispatch_.cold_.loop;
        return ticket_.active() && r.contract(0) && provider_.attached() &&
            d.owner.getWorkLoop()==loop && !loop->onThread() && !loop->inGate() &&
            (opened ? d.pci.isOpen(&d.owner) : !d.pci.isOpen()) &&
            r.contract(0) && ticket_.active();
    }

    bool beforeOpen() {
        auto &r=provider_.reservation_;
        auto &a=r.allocation_;
        auto &d=a.device;
        if (!unchangedOwner(false) || d.mapper.getPageSize()!=4096 ||
            !d.mapper.metaCast("AppleVTDDeviceMapper")) return false;
        // The mapper can be private and have no registry ID. Compare
        // retained objects and verify the actual BAR again after open.
        OSObject *parent=d.pci.copyProperty("iommu-parent");
        const auto system=__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE);
        const bool valid=d.binding.bound(reinterpret_cast<uintptr_t>(system),
            reinterpret_cast<uintptr_t>(&d.mapper),
            reinterpret_cast<uintptr_t>(OSDynamicCast(IOMapper,parent)));
        OSSafeReleaseNULL(parent);
        if (!valid || !unchangedOwner(false)) return false;
        IOByteCount size=0;
        if (r.bar.getLength()!=0x1000000 ||
            r.bar.getPhysicalSegment(0,&size,kIOMemoryMapperNone)!=a.base || size!=0x1000000 ||
            !unchangedOwner(false)) return false;
        return same(pciState(&d.pci),{true,0,0}) && ticket_.active() &&
            d.pci.configRead32(kIOPCIConfigBaseAddress0)==a.base && unchangedOwner(false) &&
            power_.captureClosed(dispatch_.cold_.isolation,r.bar) && unchangedOwner(false);
    }

    Custody closeUnchanged(JobReport &result) {
        auto &d=provider_.reservation_.allocation_.device;
        // Only an unchanged, definitely owned open with no programming
        // attempts qualifies. Never write PCI Command to force this path.
        if (power_.attempted || !provider_.exact(0) || !dispatch_.held()) return Custody::isolated;
        d.pci.close(&d.owner);
        const bool closed=provider_.closed();
        result.copy.drain=dispatch_.finish(closed);
        return closed ? Custody::programmerClosed : Custody::failed;
    }

    Custody acquireAndTransfer(JobReport &result,uint32_t tag) {
        auto &d=provider_.reservation_.allocation_.device;
        if (!ticket_.move(ColdTicket::fresh,ColdTicket::opening) || !ticket_.power_.enter())
            return Custody::unopened;
        if (!beforeOpen() || !provider_.closed() || !unchangedOwner(false)) {
            result.copy.drain=dispatch_.finish(true);
            return Custody::unopened;
        }
        if (!d.pci.open(&d.owner)) {
            // A failed request cannot grant us the right to close a client.
            if (d.pci.isOpen(&d.owner)) return Custody::isolated;
            result.copy.drain=dispatch_.finish(true);
            return Custody::unopened;
        }
        if (!ticket_.active() || !provider_.reservation_.contract(0))
            return closeUnchanged(result);
        // Never retry a failed mapper, BAR or interrupt observation in a
        // cleanup predicate. Even a transient replacement ends this open.
        if (!unchangedOwner(true) || !provider_.exact(0) || !unchangedOwner(true))
            return Custody::isolated;
        return transfer(result,tag);
    }

public:
    // Alternative to run() for a closed device. No open is transferred
    // back to the caller. A failed or uncertain close retains all pins.
    [[nodiscard]] JobReport openAndRun(uint32_t tag) {
        if (!claim(fresh)) return {};
        JobReport result{};
        result.custody=Custody::unopened;
        if (admit(tag,true)) {
            opening_=true;
            provider_.pin();
            result.custody=acquireAndTransfer(result,tag);
            memory_.unprotect();
            if (result.custody==Custody::programmerClosed || result.custody==Custody::copyClosed ||
                result.custody==Custody::unopened) provider_.drop();
        }
#ifdef ORCHARD_COLD_WATCH
        finishWake(result);
#endif
        ticket_.revoke();
        const bool needsReset=result.custody==Custody::isolated && result.copy.provider==Exit::isolated;
        __atomic_store_n(&state_,needsReset ? pinned : spent,__ATOMIC_RELEASE);
        return result;
    }
