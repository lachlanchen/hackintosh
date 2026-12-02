// Optional camera-only trial. No CIO2 mapping, DMA, IR controls or user-mapped registers.
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/acpi/IOACPIPlatformDevice.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <kern/task.h>
#include <libkern/OSByteOrder.h>
#include "VoodooSerial/VoodooSerial/VoodooI2C/VoodooI2CDevice/VoodooI2CDeviceNub.hpp"

#include "FrontPads.hpp"

class OrchardFrontID : public IOService {
    OSDeclareDefaultStructors(OrchardFrontID)
    IOLock *lock=nullptr;
    bool healthy=true;
public:
    bool start(IOService *provider) override {
        auto nub=OSDynamicCast(VoodooI2CDeviceNub,provider);
        auto id=nub ? OSDynamicCast(OSData,nub->getProperty("compatible")) : nullptr;
        IOService *parent=provider;
        while (parent && !OSDynamicCast(IOPCIDevice,parent)) parent=parent->getProvider();
        auto pci=OSDynamicCast(IOPCIDevice,parent);
        if (!id || !id->isEqualTo("INT33BE",sizeof("INT33BE")) || strcmp(nub->getName(),"CAMF") ||
            !pci || pci->configRead32(kIOPCIConfigVendorID)!=0x9d628086 || !IOService::start(provider)) return false;
        lock=IOLockAlloc();
        if (!lock) return false;
        setProperty("ProbeResult","idle"); registerService(); return true;
    }
    void free() override { if (lock) IOLockFree(lock); IOService::free(); }
    IOReturn setProperties(OSObject *obj) override {
        if (IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
            return kIOReturnNotPrivileged;
        auto d=OSDynamicCast(OSDictionary,obj);
        if (!d || d->getCount()!=1 || d->getObject("ReadFrontID")!=kOSBooleanTrue) return kIOReturnBadArgument;
        IOLockLock(lock);
        auto nub=OSDynamicCast(VoodooI2CDeviceNub,getProvider());
        const char *state="provider unavailable";
        IOReturn rc=kIOReturnNotReady;
        if (healthy && nub && !isInactive() && !nub->isInactive()) {
            Pads p;
            state="GPIO resources unavailable";
            if (p.map()) {
                state="pads not idle host outputs";
                if (p.idle(Pads::led) && p.idle(Pads::clk) && p.idle(Pads::rst)) {
                    state="power sequence failed";
                    if (p.put(Pads::led,true) && p.put(Pads::clk,true)) {
                        IOSleep(2);
                        if (p.put(Pads::rst,true)) {
                            IOSleep(10);
                            UInt8 reg[]={0x30,0x0a}, id[2]={};
                            rc=nub->writeReadI2C(reg,2,id,2);
                            if (rc!=kIOReturnSuccess) state="sensor did not answer";
                            else if (id[0]!=0x56 || id[1]!=0x90) { state="unexpected sensor ID"; rc=kIOReturnNoDevice; }
                            else state="OV5693 ID 0x5690";
                        }
                    }
                    const bool reset=p.put(Pads::rst,false);
                    IOSleep(1);
                    const bool clock=p.put(Pads::clk,false);
                    if (!(reset && clock && p.put(Pads::led,false))) {
                        healthy=false; state="power-off unconfirmed"; rc=kIOReturnIOError;
                    }
                }
            }
        } else if (!healthy) state="power-off unconfirmed";
        setProperty("ProbeResult",state);
        IOLockUnlock(lock); return rc;
    }
};
OSDefineMetaClassAndStructors(OrchardFrontID,IOService)
