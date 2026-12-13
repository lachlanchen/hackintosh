#include "Qualification.hpp"
#include "ApertureCard.hpp"
#include "MapperSession.hpp"
#include <IOKit/IOUserClient.h>
#include <sys/kauth.h>

// Only the isolated mapper profile can match this service. It has no display,
// engine, power, bus-master or command submission interface.
class OrchardGP106Qualification : public IOService {
    OSDeclareDefaultStructors(OrchardGP106Qualification)
    orchard::Qualification gate;
    IOReturn identifyOnce(IOPCIDevice *);
    IOReturn mapOnce(IOPCIDevice *);
public:
    bool start(IOService *provider) override;
    IOReturn setProperties(OSObject *value) override;
};
OSDefineMetaClassAndStructors(OrchardGP106Qualification, IOService)

namespace {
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
    orchard::Config sample() {
        const auto c=Session::sample();
        if (orchard::same(c,expected)) return c;
        return {false,0xffff,-1};
    }
};
}

bool OrchardGP106Qualification::start(IOService *provider) {
    auto pci=OSDynamicCast(IOPCIDevice,provider);
    if (!supported(pci) || !IOService::start(provider) ||
        !setProperty("OrchardApertureState","waiting-for-local-request") ||
        !setProperty("OrchardTrainingMemoryState","awaiting-identity")) return false;
    registerService();
    return true;
}

IOReturn OrchardGP106Qualification::identifyOnce(IOPCIDevice *pci) {
    if (!gate.beginIdentity()) return kIOReturnExclusiveAccess;
    if (!setProperty("OrchardApertureState","checking")) return kIOReturnNoMemory;
    orchard::Evidence e;
    const char *state;
    {
        Card card{pci,this};
        state=orchard::identify(card,e,true);
    }
    orchard::Config closed{false,0xffff,-1};
    if (e.read && e.changed && e.restored && !isInactive() && getProvider()==pci &&
        !pci->isOpen() && supported(pci)) closed=orchard::pciState(pci);
    const bool ok=orchard::Qualification::confirmed(e,closed);
    if (!ok && !strcmp(state,"GP106-identified"))
        state=e.boot0!=0x136000a1 ? "unexpected-hardware-id" : "final-state-not-confirmed";
    bool published=(!e.initial.card || setProperty("OrchardPCICommand",e.initial.command,16)) &&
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
    CheckedSession session{{pci,this,this},expected};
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
    if (isInactive() || !IOMapper::gSystem) return kIOReturnNotReady;
    IORegistryEntry *parent=copyParentEntry(gIOServicePlane);
    auto pci=OSDynamicCast(IOPCIDevice,parent);
    IOReturn result=kIOReturnNotReady;
    if (supported(pci) && !isInactive() && getProvider()==pci)
        result=identity ? identifyOnce(pci) : mapOnce(pci);
    OSSafeReleaseNULL(parent);
    return result;
}
