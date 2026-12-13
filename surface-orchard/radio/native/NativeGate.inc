// SPDX-License-Identifier: GPL-2.0-only
// Only this plain IOService matches the trial by default. Do not even allocate
// a Wi-Fi family subclass before the size checks and explicit local request.
#include <IOKit/IOUserClient.h>
#include <libkern/version.h>
#include <sys/kauth.h>

namespace {
bool marked(IOPCIDevice *device,const char *name) {
    const uint8_t one=1;
    auto tag=device ? OSDynamicCast(OSData,device->getProperty(name)) : nullptr;
    return tag && tag->isEqualTo(&one,1);
}

bool surfaceRadio(IOPCIDevice *device) {
    if (!device || device->isInactive() || !marked(device,"orchard,native-wifi-trial") ||
        version_major!=24 || version_minor!=6 || version_revision!=0) return false;
    auto root=IORegistryEntry::getRegistryRoot();
    OSObject *versionValue=root ? root->copyProperty("OS Build Version") : nullptr;
    auto build=OSDynamicCast(OSString,versionValue);
    const bool supported=build && build->isEqualTo("24G720");
    OSSafeReleaseNULL(versionValue);
    if (!supported) return false;
    auto value=[&](const char *key,uint32_t expected) {
        auto data=OSDynamicCast(OSData,device->getProperty(key));
        return data && data->isEqualTo(&expected,sizeof(expected));
    };
    auto path=OSDynamicCast(OSString,device->getProperty("acpi-path"));
    return path && path->isEqualTo("IOACPIPlane:/_SB/PCI0@0/RP01@1c0000/PXSX@0") &&
        value("vendor-id",0x11ab) && value("device-id",0x2b38) &&
        value("subsystem-vendor-id",7) && value("subsystem-id",0x45e);
}

const char *differentClass() {
    struct Expected { const char *name; unsigned bytes; };
    static const Expected classes[]={
        {"IO80211Controller",sizeof(IO80211Controller)},
        {"IO80211InfraProtocol",sizeof(IO80211InfraProtocol)},
        {"IO80211InfraInterface",sizeof(IO80211InfraInterface)},
        {"IO80211SkywalkInterface",sizeof(IO80211SkywalkInterface)},
        {"IOSkywalkInterface",sizeof(IOSkywalkInterface)},
        {"IOSkywalkNetworkInterface",sizeof(IOSkywalkNetworkInterface)},
        {"IOSkywalkEthernetInterface",sizeof(IOSkywalkEthernetInterface)},
        {"IO80211WorkQueue",sizeof(IO80211WorkQueue)},
        {"IOEthernetInterface",sizeof(IOEthernetInterface)}
    };
    for (const auto &expected:classes) {
        const OSSymbol *name=OSSymbol::withCStringNoCopy(expected.name);
        if (!name) return expected.name;
        auto meta=OSMetaClass::getMetaClassWithName(name);
        name->release();
        if (!meta || meta->getClassSize()!=expected.bytes) return expected.name;
    }
    return nullptr;
}
}

class OrchardNativeGate final : public IOService {
    OSDeclareDefaultStructors(OrchardNativeGate)
    bool used=false;
public:
    bool start(IOService *provider) override {
        auto device=OSDynamicCast(IOPCIDevice,provider);
        if (!surfaceRadio(device) || device->getProperty("orchard,native-wifi-ready") ||
            !IOService::start(provider)) return false;
        const char *mismatch=differentClass();
#ifdef ORCHARD_DRAIN_ONLY
        if (!setProperty("OrchardNativeRevision","drain-offline")) return false;
#else
        if (!setProperty("OrchardNativeRevision","binding-6")) return false;
#endif
        setProperty("OrchardNativeState",mismatch ? "incompatible" : "waiting");
        if (mismatch) setProperty("OrchardClassMismatch",mismatch);
        registerService();
        return true;
    }
    IOReturn setProperties(OSObject *value) override {
#ifdef ORCHARD_DRAIN_ONLY
        (void)value;
        return kIOReturnUnsupported;
#else
        if (kauth_getuid()!=0 ||
            IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
            return kIOReturnNotPrivileged;
        auto d=OSDynamicCast(OSDictionary,value);
        if (!d || d->getCount()!=1 || d->getObject("AttachStationV6")!=kOSBooleanTrue)
            return kIOReturnBadArgument;
        auto device=OSDynamicCast(IOPCIDevice,getProvider());
        if (isInactive() || !surfaceRadio(device) || device->isOpen() || differentClass() ||
            device->getProperty("orchard,native-wifi-ready") || getProperty("OrchardClassMismatch"))
            return kIOReturnNotReady;
        if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL)) return kIOReturnExclusiveAccess;
        UInt8 one=1;
        if (!device->setProperty("orchard,native-wifi-ready",&one,1)) return kIOReturnNoMemory;
        setProperty("OrchardNativeState","matching");
        device->registerService(kIOServiceAsynchronous);
        return kIOReturnSuccess;
#endif
    }
};
OSDefineMetaClassAndStructors(OrchardNativeGate,IOService)
