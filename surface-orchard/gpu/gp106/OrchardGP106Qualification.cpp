#include "Qualification.hpp"
#include "PhysicalCard.hpp"
#include "MapperSession.hpp"
#ifdef ORCHARD_PMU_FENCED
#include "IdentityFence.hpp"
#endif
#ifdef ORCHARD_HOST_SURVEY
#ifndef ORCHARD_DOMAIN_LEASE
#error "Host survey requires a held, power-aware device mapper"
#endif
#include "HostSurvey.hpp"
#endif
#ifdef ORCHARD_CAPACITY_ONLY
#include "CapacityTrial.hpp"
#endif
#include <IOKit/IOUserClient.h>
#include <sys/kauth.h>
#ifdef ORCHARD_BOARD_CAPTURE
#include <sys/proc.h>
#include <libkern/c++/OSData.h>
#endif
#if defined(ORCHARD_DOMAIN_LEASE) && !defined(ORCHARD_POWER_DRAIN)
#error "A retained domain requires serialized power-aware qualification"
#endif
#ifdef ORCHARD_POWER_DRAIN
#include <kern/clock.h>
#ifndef ORCHARD_ENGINE_PATHS
#error "The power drain is only built with the private engine reader"
#endif
#endif
#ifdef ORCHARD_BOARD_WINDOW
#include <IOKit/IOLib.h>
#endif

// Only the isolated mapper profile can match this service. It has no display,
// engine, power, bus-master or command submission interface.
class OrchardGP106Qualification : public IOService {
    OSDeclareDefaultStructors(OrchardGP106Qualification)
    orchard::Qualification gate;
    orchard::MapperBinding binding{};
    IOReturn identifyOnce(IOPCIDevice *);
    IOReturn mapOnce(IOPCIDevice *);
#ifdef ORCHARD_CAPACITY_ONLY
    orchard::pascal::frame::CapacityGate capacity;
    uint64_t powerGeneration=1;
#ifdef ORCHARD_POWER_DRAIN
    orchard::PowerDrain window;
#ifdef ORCHARD_DOMAIN_LEASE
    orchard::DomainLease<IOMapper> domain;
    bool boardPending=false;
#endif
    static uint64_t nowNs() {
        uint64_t ticks=0,ns=0;
        clock_get_uptime(&ticks);
        absolutetime_to_nanoseconds(ticks,&ns);
        return ns;
    }
    void invalidate(bool retire=true) {
#ifdef ORCHARD_BOARD_CAPTURE
        saved.cancel();
#endif
        if (retire) window.retire();
        __atomic_add_fetch(&powerGeneration,1,__ATOMIC_ACQ_REL);
#ifdef ORCHARD_DOMAIN_LEASE
        // A worker retains its own mapper until close. Drop the extra
        // between-request reference on idle power loss as well as detach.
        domain.retire();
#endif
        revokeReport();
    }
    void revokeReport() {
        // The board-aware camera and radio both require this base policy.
#ifdef ORCHARD_DOMAIN_LEASE
        removeProperty("OrchardDomainPolicy");
#endif
        removeProperty("OrchardAperturePolicy");
        removeProperty("OrchardPowerWindow");
    }
#else
    void invalidate() { __atomic_add_fetch(&powerGeneration,1,__ATOMIC_ACQ_REL); }
#endif
    IOReturn capacityOnce(IOPCIDevice *);
#ifdef ORCHARD_BOARD_WINDOW
    orchard::pascal::frame::CapacityGate board;
#ifdef ORCHARD_BOARD_CAPTURE
    mutable orchard::pascal::frame::CapturedBoard<OSData> saved;
    IOReturn boardOnce(IOPCIDevice *,OSData *&);
#else
    IOReturn boardOnce(IOPCIDevice *);
#endif
#endif
#endif
public:
    bool start(IOService *provider) override;
    IOReturn setProperties(OSObject *value) override;
#ifdef ORCHARD_BOARD_CAPTURE
    using IOService::copyProperty;
    OSObject *copyProperty(const char *key) const override {
        // Not a registry property: there is no enumerable ROM, and no
        // hardware is touched by this getter. Transfer one owned retain.
        if (!key || __builtin_strcmp(key,"OrchardGP106BoardCopy"))
            return IOService::copyProperty(key);
        const bool allowed=kauth_getuid()==0 && !isInactive() &&
            IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)==kIOReturnSuccess &&
            __atomic_load_n(&powerGeneration,__ATOMIC_ACQUIRE)==1;
        OSData *copy=saved.take(allowed,current_task(),proc_selfpid(),nowNs());
        if (copy && (isInactive() || __atomic_load_n(&powerGeneration,__ATOMIC_ACQUIRE)!=1))
            OSSafeReleaseNULL(copy);
        return copy;
    }
    void free() override {
        saved.cancel();
        IOService::free();
    }
#endif
#ifdef ORCHARD_CAPACITY_ONLY
#ifdef ORCHARD_POWER_DRAIN
    IOReturn powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *source) override {
        const auto wait=source && source==getProvider() ? window.will(nowNs()) : 0;
        invalidate(!wait);
        return wait ? static_cast<IOReturn>(wait) : kIOPMAckImplied;
    }
#else
    IOReturn powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *) override {
        invalidate();
        return kIOPMAckImplied;
    }
#endif
    IOReturn powerStateDidChangeTo(IOPMPowerFlags,unsigned long,IOService *) override {
        invalidate();
        return kIOPMAckImplied;
    }
    bool willTerminate(IOService *provider,IOOptionBits options) override {
        invalidate();
        return IOService::willTerminate(provider,options);
    }
    void stop(IOService *provider) override {
        invalidate();
        provider->deRegisterInterestedDriver(this);
        IOService::stop(provider);
    }
#endif
};
OSDefineMetaClassAndStructors(OrchardGP106Qualification, IOService)

namespace {
uintptr_t systemMapper() {
    return reinterpret_cast<uintptr_t>(__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE));
}

bool supported(IOPCIDevice *pci) {
    return matchesTrial(pci,true);
}

inline bool Session::identified() {
    // The one-shot gate has checked the BOOT0 evidence internally. There
    // is no separate identity driver or trust in mutable registry results.
    return client==identity && !client->isInactive() && client->getProvider()==pci && supported(pci);
}

struct CheckedSession : Session {
    orchard::Config expected;
    orchard::MapperBinding binding;
#ifdef ORCHARD_POWER_DRAIN
    const orchard::PowerDrain &window;
#ifdef ORCHARD_DOMAIN_LEASE
    orchard::DomainLease<IOMapper> &domain;
#endif
    bool open() { return window.running() && Session::open(); }
#ifdef ORCHARD_HOST_SURVEY
    const char *survey="not-run";
    static bool validSurvey(void *context) {
        auto &s=*static_cast<CheckedSession *>(context);
        return s.mapper && orchard::same(s.expected,s.sample());
    }
    const char *exercise() {
        if (!window.running()) return "power-interrupted";
        const char *first=Session::exercise();
        if (status!=kIOReturnSuccess) return first;
        const auto r=orchard::pascal::copy::HostSurvey::exercise(*mapper,validSurvey,this);
        survey=r.stage;
        status=r.cleanup==kIOReturnSuccess ? r.status : r.cleanup;
        return r.released() ? first : "host-mapping-not-confirmed";
    }
#else
    const char *exercise() {
        return window.running() ? Session::exercise() : "power-interrupted";
    }
#endif
#endif
#ifdef ORCHARD_CAPACITY_ONLY
    uint64_t selected=0;
    bool selectMapper() {
#ifdef ORCHARD_POWER_DRAIN
        if (!window.running()) return false;
#endif
        if (!Session::selectMapper()) return false;
        selected=mapper->getRegistryEntryID();
#ifdef ORCHARD_DOMAIN_LEASE
        if (selected==pci->getRegistryEntryID() || !domain.acquire(*mapper) ||
            mapper->getRegistryEntryID()!=selected || !window.running()) {
            selection="not-pinned";
            return false;
        }
        return true;
#else
        return selected!=0;
#endif
    }
#endif
    bool stillBound() const {
#ifdef ORCHARD_POWER_DRAIN
        if (!window.running()) return false;
#endif
        if (!binding.ready(systemMapper()) || pci->isInactive() || client->isInactive() ||
            client->getProvider()!=pci) return false;
        if (!mapper) return true;
        auto parent=pci->copyProperty("iommu-parent");
        const bool valid=binding.bound(systemMapper(),reinterpret_cast<uintptr_t>(mapper),
                                       reinterpret_cast<uintptr_t>(OSDynamicCast(IOMapper,parent))) &&
#ifdef ORCHARD_DOMAIN_LEASE
                         domain.same(*mapper) && mapper->getRegistryEntryID()==selected &&
#endif
                         !mapper->isInactive() && mapper->getPageSize()==4096 && pci->isOpen(client);
        OSSafeReleaseNULL(parent);
        return valid;
    }
    orchard::Config sample() {
        if (stillBound()) {
#ifdef ORCHARD_PMU_FENCED
            const auto c=orchard::quietConfig(*pci,[&] {
                return window.running() && !client->isInactive() && client->getProvider()==pci &&
                    !pci->isInactive() && window.running();
            });
#else
            const auto c=Session::sample();
#endif
            if (orchard::same(c,expected)) return c;
        }
        return {false,0xffff,-1};
    }
    void close() {
        Session::close();
        mapper=nullptr;
    }
};
}

#ifdef ORCHARD_CAPACITY_ONLY
#include "CapacitySession.hpp"
#endif

bool OrchardGP106Qualification::start(IOService *provider) {
    auto pci=OSDynamicCast(IOPCIDevice,provider);
    if (!supported(pci) || !IOService::start(provider) ||
#ifdef ORCHARD_CAPACITY_ONLY
#ifdef ORCHARD_BOARD_WINDOW
#ifdef ORCHARD_BOARD_AUDIT
#ifdef ORCHARD_PMU_STATUS
#ifdef ORCHARD_PMU_SETTLE
        !setProperty("OrchardBoardBudget",ORCHARD_POWER_BUDGET) ||
        !setProperty("OrchardLayoutPolicy",ORCHARD_POWER_POLICY) ||
#else
        !setProperty("OrchardBoardBudget","one-status-v1") ||
        !setProperty("OrchardLayoutPolicy","state-v11") ||
#endif
#elif defined(ORCHARD_ROM_PASSES)
        !setProperty("OrchardBoardBudget","two-passes-v1") ||
#ifdef ORCHARD_BOARD_CAPTURE
        !setProperty("OrchardLayoutPolicy","capture-v10") ||
#elif defined(ORCHARD_BOARD_SHAPE)
        !setProperty("OrchardLayoutPolicy","one-v9") ||
#elif defined(ORCHARD_BOARD_TRAILER)
        !setProperty("OrchardLayoutPolicy","dock-v8") ||
#elif defined(ORCHARD_BOARD_BRIDGE)
        !setProperty("OrchardLayoutPolicy","bridge-v7") ||
#elif defined(ORCHARD_BOARD_STEP)
        !setProperty("OrchardLayoutPolicy","step-v6") ||
#elif defined(ORCHARD_BOARD_PROOF)
        !setProperty("OrchardLayoutPolicy","proof-v5") ||
#elif defined(ORCHARD_BOARD_SPAN)
        !setProperty("OrchardLayoutPolicy","span-v4") ||
#elif defined(ORCHARD_BOARD_MIRROR)
        !setProperty("OrchardLayoutPolicy","mirror-v3") ||
#elif defined(ORCHARD_BOARD_OWNER)
        !setProperty("OrchardLayoutPolicy","directory-v2") ||
#endif
#endif
        !setProperty("OrchardAperturePolicy","board-audit-v1") ||
#elif defined(ORCHARD_PMU_WINDOW)
        !setProperty("OrchardAperturePolicy","board-pmu-v1") ||
#elif defined(ORCHARD_BOOT_LIMITS)
        !setProperty("OrchardAperturePolicy","board-sizing-v1") ||
#else
        !setProperty("OrchardAperturePolicy","board-v1") ||
#endif
#ifdef ORCHARD_ENGINE_PATHS
#ifdef ORCHARD_POWER_DRAIN
#ifdef ORCHARD_DOMAIN_LEASE
#ifdef ORCHARD_HOST_SURVEY
        !setProperty("OrchardDomainPolicy","direct-survey-v1") ||
#else
        !setProperty("OrchardDomainPolicy","direct-retain-v1") ||
#endif
#endif
        !setProperty("OrchardPathPolicy","domains-v2") ||
        !setProperty("OrchardPowerWindow","drain-v1") ||
#else
        !setProperty("OrchardPathPolicy","domains-v1") ||
#endif
#endif
        !setProperty("OrchardBoardState","awaiting-inventory") ||
#elif defined(ORCHARD_INVENTORY_ONLY)
        !setProperty("OrchardAperturePolicy","inventory-v1") ||
#else
        !setProperty("OrchardAperturePolicy","capacity-v1") ||
#endif
        !setProperty("OrchardCapacityState","awaiting-memory") ||
#else
        !setProperty("OrchardAperturePolicy","physical-v2") ||
#endif
        !setProperty("OrchardApertureState","waiting-for-local-request") ||
        !setProperty("OrchardTrainingMemoryState","awaiting-identity")) return false;
#ifdef ORCHARD_CAPACITY_ONLY
    if (!provider->registerInterestedDriver(this)) return false;
#endif
    registerService();
    return true;
}

IOReturn OrchardGP106Qualification::identifyOnce(IOPCIDevice *pci) {
    if (!gate.beginIdentity()) return kIOReturnExclusiveAccess;
    if (!setProperty("OrchardApertureState","checking")) return kIOReturnNoMemory;
    binding.system=systemMapper();
    if (!binding.ready(systemMapper())) {
        setProperty("OrchardApertureState","final-state-not-confirmed");
        setProperty("OrchardTrainingMemoryState","blocked");
        return kIOReturnNotReady;
    }
    orchard::Evidence e;
    const char *state, *detail;
    bool dropped;
    {
#ifdef ORCHARD_PMU_FENCED
        orchard::IdentityFence<PhysicalCard> card{pci,this,window,nowNs};
#else
        PhysicalCard card{pci,this};
#endif
#ifdef ORCHARD_POWER_DRAIN
        state=orchard::identify(card,e,window,true);
#else
        state=orchard::identify(card,e,true);
#endif
        dropped=card.dropPage();
        detail=dropped ? card.detail : "unmap-failed";
    }
    orchard::Config closed{false,0xffff,-1};
    if (dropped && e.read && e.changed && e.restored && !isInactive() && getProvider()==pci &&
        !pci->isOpen() && supported(pci) && binding.ready(systemMapper())) {
#ifdef ORCHARD_PMU_FENCED
        closed=orchard::quietConfig(*pci,[&] {
            return window.running() && !isInactive() && getProvider()==pci && !pci->isInactive() &&
                !pci->isOpen() && window.running();
        });
#else
        closed=orchard::pciState(pci);
#endif
    }
#ifdef ORCHARD_POWER_DRAIN
    const bool ok=window.running() && orchard::Qualification::confirmed(e,closed);
#else
    const bool ok=orchard::Qualification::confirmed(e,closed);
#endif
    if (!ok && !strcmp(state,"GP106-identified"))
        state=e.boot0!=0x136000a1 ? "unexpected-hardware-id" : "final-state-not-confirmed";
    bool published=setProperty("OrchardBAR0Check",detail) &&
        (!e.initial.card || setProperty("OrchardPCICommand",e.initial.command,16)) &&
        (e.initial.power<0 || setProperty("OrchardPCIDState",static_cast<unsigned>(e.initial.power),8)) &&
        (!e.read || setProperty("OrchardBoot0",e.boot0,32)) &&
        setProperty("OrchardDecodeEnableIssued",e.changed) &&
        setProperty("OrchardDecodeRestored",e.restored) &&
        setProperty("OrchardApertureState",state) &&
        setProperty("OrchardTrainingMemoryState",ok ? "waiting-for-local-request" : "blocked");
    if (!gate.finishIdentity(e,closed,published))
        return published ? kIOReturnIOError : kIOReturnNoMemory;
    return kIOReturnSuccess;
}

IOReturn OrchardGP106Qualification::mapOnce(IOPCIDevice *pci) {
    orchard::Config expected;
    if (!gate.beginMemory(expected)) return kIOReturnNotReady;
    if (!setProperty("OrchardTrainingMemoryState","checking")) return kIOReturnNoMemory;
#ifdef ORCHARD_DOMAIN_LEASE
    CheckedSession session{{pci,this,this},expected,binding,window,domain};
#elif defined(ORCHARD_POWER_DRAIN)
    CheckedSession session{{pci,this,this},expected,binding,window};
#else
    CheckedSession session{{pci,this,this},expected,binding};
#endif
#ifdef ORCHARD_CAPACITY_ONLY
    const auto generation=__atomic_load_n(&powerGeneration,__ATOMIC_ACQUIRE);
    const auto endpoint=pci->getRegistryEntryID();
#endif
    const char *state=orchard::qualifyMemory(session);
#ifdef ORCHARD_HOST_SURVEY
    if (!setProperty("OrchardHostMapping",session.survey)) return kIOReturnNoMemory;
#endif
#ifdef ORCHARD_DOMAIN_LEASE
    if (!setProperty("OrchardMapperCheck",session.selection)) return kIOReturnNoMemory;
#endif
    if (!setProperty("OrchardTrainingMemoryStatus",static_cast<UInt32>(session.status),32) ||
        !setProperty("OrchardTrainingMemoryState",state)) return kIOReturnNoMemory;
#ifdef ORCHARD_CAPACITY_ONLY
    if (strcmp(state,"training-memory-prepared-and-released")) return kIOReturnIOError;
    const bool released=session.status==kIOReturnSuccess && !isInactive() && getProvider()==pci &&
        supported(pci) && !pci->isOpen() && pci->getRegistryEntryID()==endpoint &&
#ifdef ORCHARD_POWER_DRAIN
        window.running() &&
#endif
        __atomic_load_n(&powerGeneration,__ATOMIC_ACQUIRE)==generation;
#ifdef ORCHARD_DOMAIN_LEASE
    orchard::pascal::frame::Receipt receipt{expected,endpoint,session.selected,generation,&domain};
    // The open has already closed. Reject an absent or replaced parent
    // before advertising a second request, even on a successful mapping.
    CapacitySession closed{{pci,this,this},binding,powerGeneration};
    if (!released || !closed.released(receipt)) {
        setProperty("OrchardCapacityState","post-close-domain-changed");
        return kIOReturnNotReady;
    }
#endif
    if (!released || !setProperty("OrchardCapacityState","waiting-for-local-request") ||
#ifdef ORCHARD_DOMAIN_LEASE
        !capacity.arm(receipt,released)) {
#else
        !capacity.arm({expected,endpoint,session.selected,generation},released)) {
#endif
        setProperty("OrchardCapacityState","blocked");
        return kIOReturnNotReady;
    }
    return kIOReturnSuccess;
#else
    return !strcmp(state,"training-memory-prepared-and-released") ? kIOReturnSuccess : kIOReturnIOError;
#endif
}

#ifdef ORCHARD_CAPACITY_ONLY
IOReturn OrchardGP106Qualification::capacityOnce(IOPCIDevice *pci) {
    using namespace orchard::pascal::frame;
    Receipt receipt{};
    if (!capacity.take(receipt)) return kIOReturnNotReady;
    if (!setProperty("OrchardCapacityState","checking")) return kIOReturnNoMemory;
    CapacitySession session{{pci,this,this},binding,powerGeneration};
#ifdef ORCHARD_WORD_REVIEW
    session.wordWindow=&window;
#endif
    Measurement result{};
    const char *error=readCapacity(session,receipt,result);
    if (error) {
        setProperty("OrchardCapacityState",error);
        return kIOReturnIOError;
    }
#ifdef ORCHARD_INVENTORY_ONLY
#ifdef ORCHARD_ENGINE_PATHS
    if (result.paths && !setProperty("OrchardEnginePaths",result.paths,ORCHARD_WORD_PROPERTY_BITS))
        return kIOReturnNoMemory;
#endif
    if (result.state==Observation::NeedsInit || result.state==Observation::UnknownTable) {
        const char *state=result.state==Observation::NeedsInit
            ? "init-needed-and-released" : "unknown-table-and-released";
#ifdef ORCHARD_BOARD_WINDOW
        if (boardEligible(result)) {
            if (!setProperty("OrchardCapacityState",state) ||
                !setProperty("OrchardBoardState","waiting-for-local-request") ||
                !board.arm(receipt,session.released(receipt))) {
                setProperty("OrchardBoardState","blocked");
                return kIOReturnNotReady;
            }
#ifdef ORCHARD_DOMAIN_LEASE
            boardPending=true;
#endif
            return kIOReturnSuccess;
        }
        if (!setProperty("OrchardBoardState","not-applicable")) return kIOReturnNoMemory;
#endif
        return setProperty("OrchardCapacityState",state) ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    if (result.state!=Observation::Complete) return kIOReturnIOError;
#ifdef ORCHARD_BOARD_WINDOW
    if (!setProperty("OrchardBoardState","not-applicable")) return kIOReturnNoMemory;
#endif
    if (!setProperty("OrchardCopyMask",result.present,32) ||
        !setProperty("OrchardUnsharedMask",result.unshared,32)) return kIOReturnNoMemory;
    const auto &out=result.size;
#else
    const auto &out=result;
#endif
    if (!setProperty("OrchardVRAMMiB",out.nominal>>20,32) ||
        !setProperty("OrchardAddressableMiB",out.addressable>>20,32) ||
        !setProperty("OrchardCapacityState","size-confirmed-and-released")) return kIOReturnNoMemory;
    return kIOReturnSuccess;
}
#endif

#ifdef ORCHARD_BOARD_WINDOW
#include "BoardRequest.inc"
#endif

IOReturn OrchardGP106Qualification::setProperties(OSObject *value) {
    if (kauth_getuid()!=0 ||
        IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
        return kIOReturnNotPrivileged;
    auto dict=OSDynamicCast(OSDictionary,value);
    if (!dict || dict->getCount()!=1) return kIOReturnBadArgument;
    const bool identity=dict->getObject("IdentifyGP106")==kOSBooleanTrue;
#ifdef ORCHARD_CAPACITY_ONLY
    const bool memory=dict->getObject("QualifyTrainingMemory")==kOSBooleanTrue;
#ifdef ORCHARD_BOARD_WINDOW
#ifdef ORCHARD_BOARD_AUDIT
#ifdef ORCHARD_BOARD_CAPTURE
    OSData *captured=nullptr;
    const bool inspectBoard=dict->getObject("CaptureSurfaceGP106ROM")==kOSBooleanTrue;
#elif defined(ORCHARD_PMU_STATUS)
    const bool inspectBoard=dict->getObject("ObserveGP106Power")==kOSBooleanTrue;
#else
    const bool inspectBoard=dict->getObject("AuditGP106BoardLayout")==kOSBooleanTrue;
#endif
    const bool decline=dict->getObject("RetireUnusedGP106")==kOSBooleanTrue;
    if (!identity && !memory && !inspectBoard && !decline &&
        dict->getObject("InspectGP106Inventory")!=kOSBooleanTrue)
#else
    const bool inspectBoard=dict->getObject("CheckGP106BoardLayout")==kOSBooleanTrue;
    if (!identity && !memory && !inspectBoard && dict->getObject("InspectGP106Inventory")!=kOSBooleanTrue)
#endif
#elif defined(ORCHARD_INVENTORY_ONLY)
    if (!identity && !memory && dict->getObject("InspectGP106Inventory")!=kOSBooleanTrue)
#else
    if (!identity && !memory && dict->getObject("MeasureGP106Capacity")!=kOSBooleanTrue)
#endif
#else
    if (!identity && dict->getObject("QualifyTrainingMemory")!=kOSBooleanTrue)
#endif
        return kIOReturnBadArgument;
    const orchard::MapperBinding system{systemMapper()};
    if (isInactive() || !system.ready(systemMapper())) return kIOReturnNotReady;
    IORegistryEntry *parent=copyParentEntry(gIOServicePlane);
    auto pci=OSDynamicCast(IOPCIDevice,parent);
    IOReturn result=kIOReturnNotReady;
#ifdef ORCHARD_CAPACITY_ONLY
#ifdef ORCHARD_POWER_DRAIN
    if (!pci || !window.enter()) {
        OSSafeReleaseNULL(parent);
        return kIOReturnNotReady;
    }
#ifdef ORCHARD_DOMAIN_LEASE
    boardPending=false;
#endif
#endif
    if (supported(pci) && !isInactive() && getProvider()==pci) {
#ifdef ORCHARD_BOARD_AUDIT
        if (decline) {
            if (!pci->isOpen() && gate.declineUnused() && window.running() &&
                __atomic_load_n(&powerGeneration,__ATOMIC_ACQUIRE)==1 && !pci->isOpen()) result=kIOReturnSuccess;
        } else
#endif
        if (identity) result=identifyOnce(pci);
        else if (memory) result=mapOnce(pci);
#ifdef ORCHARD_BOARD_WINDOW
#ifdef ORCHARD_BOARD_CAPTURE
        else if (inspectBoard) result=boardOnce(pci,captured);
#else
        else if (inspectBoard) result=boardOnce(pci);
#endif
#endif
        else result=capacityOnce(pci);
    }
#ifdef ORCHARD_POWER_DRAIN
    // Only successful memory -> inventory -> optional board transitions
    // retain the mapper. No service open or DMA backing crosses the gap.
#ifdef ORCHARD_DOMAIN_LEASE
    if (result!=kIOReturnSuccess || (!identity && !memory && !boardPending)) domain.retire();
#endif
    // The parent retain outlives the last PCI close and any owed PM ack.
    const auto out=window.leave(nowNs,[&] {
        return pci->acknowledgePowerChange(this)==kIOReturnSuccess;
    });
    if (out!=orchard::PowerDrain::Exit::complete) {
#ifdef ORCHARD_DOMAIN_LEASE
        domain.retire();
#endif
        revokeReport();
        result=out==orchard::PowerDrain::Exit::ackFailed ? kIOReturnIOError : kIOReturnNotReady;
    }
#ifdef ORCHARD_BOARD_AUDIT
#ifdef ORCHARD_BOARD_CAPTURE
    if (captured) {
        if (result!=kIOReturnSuccess || !supported(pci) || isInactive() || getProvider()!=pci ||
            pci->isOpen() || __atomic_load_n(&powerGeneration,__ATOMIC_ACQUIRE)!=1 ||
            !saved.publish(captured,current_task(),proc_selfpid(),nowNs()) ||
            !setProperty("OrchardBoardState","surface-image-and-released") ||
            __atomic_load_n(&powerGeneration,__ATOMIC_ACQUIRE)!=1) {
            saved.cancel();
            setProperty("OrchardBoardState","copy-unavailable");
            result=kIOReturnNotReady;
        }
        captured->release();
    }
#endif
    if (decline && result==kIOReturnSuccess) {
        if (!supported(pci) || isInactive() || getProvider()!=pci || pci->isOpen() ||
            __atomic_load_n(&powerGeneration,__ATOMIC_ACQUIRE)!=1 ||
            !setProperty("OrchardApertureState","unused-and-retired") ||
            __atomic_load_n(&powerGeneration,__ATOMIC_ACQUIRE)!=1) {
            revokeReport();
            result=kIOReturnNotReady;
        }
    }
#endif
#endif
#else
    if (supported(pci) && !isInactive() && getProvider()==pci)
        result=identity ? identifyOnce(pci) : mapOnce(pci);
#endif
    OSSafeReleaseNULL(parent);
    return result;
}
