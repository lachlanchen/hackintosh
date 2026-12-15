#include "Qualification.hpp"
#include "PhysicalCard.hpp"
#include "MapperSession.hpp"
#include <IOKit/IOUserClient.h>
#include <sys/kauth.h>

// Only the isolated mapper profile can match this service. It has no display,
// engine, power, bus-master or command submission interface.
class OrchardGP106Qualification : public IOService {
    OSDeclareDefaultStructors(OrchardGP106Qualification)
    orchard::Qualification gate;
    orchard::MapperBinding binding{};
    IOReturn identifyOnce(IOPCIDevice *);
    IOReturn mapOnce(IOPCIDevice *);
public:
    bool start(IOService *provider) override;
    IOReturn setProperties(OSObject *value) override;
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
    bool stillBound() const {
        if (!binding.ready(systemMapper()) || pci->isInactive() || client->isInactive() ||
            client->getProvider()!=pci) return false;
        if (!mapper) return true;
        auto parent=pci->copyProperty("iommu-parent");
        const bool valid=binding.bound(systemMapper(),reinterpret_cast<uintptr_t>(mapper),
                                       reinterpret_cast<uintptr_t>(OSDynamicCast(IOMapper,parent))) &&
                         !mapper->isInactive() && mapper->getPageSize()==4096 && pci->isOpen(client);
        OSSafeReleaseNULL(parent);
        return valid;
    }
    orchard::Config sample() {
        if (stillBound()) {
            const auto c=Session::sample();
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

bool OrchardGP106Qualification::start(IOService *provider) {
    auto pci=OSDynamicCast(IOPCIDevice,provider);
    if (!supported(pci) || !IOService::start(provider) ||
        !setProperty("OrchardAperturePolicy","physical-v2") ||
        !setProperty("OrchardApertureState","waiting-for-local-request") ||
        !setProperty("OrchardTrainingMemoryState","awaiting-identity")) return false;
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
        PhysicalCard card{pci,this};
        state=orchard::identify(card,e,true);
        dropped=card.dropPage();
        detail=dropped ? card.detail : "unmap-failed";
    }
    orchard::Config closed{false,0xffff,-1};
    if (dropped && e.read && e.changed && e.restored && !isInactive() && getProvider()==pci &&
        !pci->isOpen() && supported(pci) && binding.ready(systemMapper())) closed=orchard::pciState(pci);
    const bool ok=orchard::Qualification::confirmed(e,closed);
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
    CheckedSession session{{pci,this,this},expected,binding};
    const char *state=orchard::qualifyMemory(session);
    if (!setProperty("OrchardTrainingMemoryStatus",static_cast<UInt32>(session.status),32) ||
        !setProperty("OrchardTrainingMemoryState",state)) return kIOReturnNoMemory;
    return !strcmp(state,"training-memory-prepared-and-released") ? kIOReturnSuccess : kIOReturnIOError;
}

IOReturn OrchardGP106Qualification::setProperties(OSObject *value) {
    if (kauth_getuid()!=0 ||
        IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
        return kIOReturnNotPrivileged;
    auto dict=OSDynamicCast(OSDictionary,value);
    if (!dict || dict->getCount()!=1) return kIOReturnBadArgument;
    const bool identity=dict->getObject("IdentifyGP106")==kOSBooleanTrue;
    if (!identity && dict->getObject("QualifyTrainingMemory")!=kOSBooleanTrue)
        return kIOReturnBadArgument;
    const orchard::MapperBinding system{systemMapper()};
    if (isInactive() || !system.ready(systemMapper())) return kIOReturnNotReady;
    IORegistryEntry *parent=copyParentEntry(gIOServicePlane);
    auto pci=OSDynamicCast(IOPCIDevice,parent);
    IOReturn result=kIOReturnNotReady;
    if (supported(pci) && !isInactive() && getProvider()==pci)
        result=identity ? identifyOnce(pci) : mapOnce(pci);
    OSSafeReleaseNULL(parent);
    return result;
}
