// Diagnostic personality: exposes measured test-pattern columns, never scene pixels.
#include "FrontExposure.hpp"
#include "OrchardBarStrip.h"

namespace {
struct TestBars {
    static constexpr uint8_t pattern=0x80;
    uint8_t strip[OC_BAR_COLUMNS*3]{};
    bool good=false;
    const char *collect(const oc_cio2_frame &f,const oc_cio2 &ring,unsigned w,unsigned h) {
        good=oc_bar_strip(f.data,f.bytes,w,h,ring.bpl,strip);
        return good ? "complete nonuniform test-mode frame" : "complete frame, uniform colour profile";
    }
};
}

class OrchardFrontFrame : public IOService {
    OSDeclareDefaultStructors(OrchardFrontFrame)
    IOLock *lock=nullptr;
    bool offline=false;
public:
    bool start(IOService *provider) override {
        auto p=OSDynamicCast(IOPCIDevice,provider);
        if (!p || p->getBusNumber()!=0 || p->getDeviceNumber()!=20 || p->getFunctionNumber()!=3 ||
            p->configRead32(0)!=0x9d328086 || !IOService::start(p)) return false;
        lock=IOLockAlloc(); if (!lock) return false;
        setProperty("ProbeResult","idle"); registerService(); return true;
    }
    void stop(IOService *provider) override {
        if (lock) { IOLockLock(lock); offline=true; IOLockUnlock(lock); }
        IOService::stop(provider);
    }
    void free() override { if (lock) IOLockFree(lock); IOService::free(); }
    IOReturn setProperties(OSObject *o) override {
        if (IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
            return kIOReturnNotPrivileged;
        auto dict=OSDynamicCast(OSDictionary,o);
        if (!dict || dict->getCount()!=1) return kIOReturnBadArgument;
        bool crop=dict->getObject("TestFrontCrop")==kOSBooleanTrue;
        if (!crop && dict->getObject("TestFrontFrame")!=kOSBooleanTrue) return kIOReturnBadArgument;
        IOLockLock(lock);
        removeProperty("TestBarStripRGB");
        const char *s="trial unavailable";
        auto p=OSDynamicCast(IOPCIDevice,getProvider());
        if (!offline && !isInactive() && p && !p->isInactive() && p->open(this)) {
            auto n=front(); s="front sensor not attached";
            if (n) {
                TestBars bars;
                s=captureFront(p,n,crop,offline,bars);
                if (bars.good && !offline) setProperty("TestBarStripRGB",bars.strip,sizeof(bars.strip));
                n->release();
            }
            p->close(this);
        }
        setProperty("ProbeResult",s);
        bool ok=!strcmp(s,"complete nonuniform test-mode frame");
        IOLockUnlock(lock);
        return ok ? kIOReturnSuccess : kIOReturnNotReady;
    }
};
OSDefineMetaClassAndStructors(OrchardFrontFrame,IOService)
