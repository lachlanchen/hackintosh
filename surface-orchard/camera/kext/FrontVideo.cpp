// One synchronous front-sensor exposure for the provisioned CMIO extension only.
#include "FrontExposure.hpp"
#include "FrontScenePacket.hpp"
#ifdef ORCHARD_REAR_ID
#include "RearID.hpp"
#endif
#include <IOKit/IODMACommand.h>
#include <sys/kauth.h>

extern "C" const char orchardFrontTeam[];
extern "C" const char orchardFrontApp[];

namespace {
bool entitlement(task_t task,const char *key,const char *value) {
    auto obj=IOUserClient::copyClientEntitlement(task,key);
    auto s=OSDynamicCast(OSString,obj);
    const bool ok=s && s->isEqualTo(value);
    OSSafeReleaseNULL(obj);
    return ok;
}
bool signedCamera(task_t task) {
    // _cmiodalassistants on 24G720; launching a copy as the desktop user is not a camera session.
    if (!orchardFrontTeam[0] || !task || task!=current_task() ||
        kauth_getuid()!=262 || kauth_getruid()!=262) return false;
    // Restricted identity comes from AMFI for the calling task, never from request data.
    auto sandbox=IOUserClient::copyClientEntitlement(task,"com.apple.security.app-sandbox");
    bool ok=sandbox==kOSBooleanTrue;
    OSSafeReleaseNULL(sandbox);
    static const char *const exceptions[]={
        "com.apple.security.cs.disable-library-validation","com.apple.security.cs.allow-jit",
        "com.apple.security.cs.allow-unsigned-executable-memory","com.apple.security.cs.allow-dyld-environment-variables",
        "com.apple.security.cs.disable-executable-page-protection","com.apple.security.get-task-allow"
    };
    for (auto key:exceptions) {
        OSObject *entry=IOUserClient::copyClientEntitlement(task,key);
        if (entry && entry!=kOSBooleanFalse) ok=false;
        OSSafeReleaseNULL(entry);
    }
    return ok && entitlement(task,"com.apple.developer.team-identifier",orchardFrontTeam) &&
           entitlement(task,"com.apple.application-identifier",orchardFrontApp);
}
struct Scene {
    static constexpr uint8_t pattern=0;
    OCFrontPacket &packet;
    uint64_t seq;
    bool good=false;
    const char *collect(const oc_cio2_frame &f,const oc_cio2 &ring,unsigned w,unsigned h) {
        if (f.buf>=ring.nbuf || f.data!=ring.buf[f.buf].va) return "invalid completed buffer";
        auto dma=static_cast<IODMACommand *>(ring.buf[f.buf].command);
        if (!dma || dma->synchronize(kIODirectionIn)!=kIOReturnSuccess) return "input sync failed";
        good=frontScenePacket(packet,f.data,w,h,ring.bpl,f.bytes,seq,f.t_us);
#ifdef ORCHARD_SCENE_WARMUP
        if (good && !frontHasPayload(packet)) return "empty raw payload";
#endif
        return good ? "complete scene" : "invalid frame geometry or time";
    }
};
}

class OrchardFrontVideo : public IOService {
    OSDeclareDefaultStructors(OrchardFrontVideo)
    IOLock *lock=nullptr;
    bool offline=false;
    uint64_t sequence=0;
#ifdef ORCHARD_REAR_ID
    bool rearBlocked=false;
#endif
public:
    bool start(IOService *provider) override {
        auto pci=OSDynamicCast(IOPCIDevice,provider);
        const UInt8 one=1;
        auto marker=pci ? OSDynamicCast(OSData,pci->getProperty("orchard,front-scene-trial")) : nullptr;
        if (!orchardFrontTeam[0] || !marker || !marker->isEqualTo(&one,1) ||
            pci->getBusNumber()!=0 || pci->getDeviceNumber()!=20 || pci->getFunctionNumber()!=3 ||
            pci->configRead32(0)!=0x9d328086 || !IOService::start(pci)) return false;
        lock=IOLockAlloc();
        if (!lock || !setProperty("FrontSceneABI",OC_FRONT_VERSION,32)) return false;
#ifdef ORCHARD_REAR_ID
        if (!setProperty("RearIDStatus","idle")) return false;
#endif
#ifdef ORCHARD_SCENE_WARMUP
        if (!setProperty("FrontSceneWarmup",ORCHARD_SCENE_WARMUP,32) ||
            !setProperty("FrontCaptureStatus","idle")) return false;
#endif
        registerService();
        return true;
    }
    IOReturn readScene(IOUserClient *client,OCFrontPacket &packet) {
        IOReturn rc=kIOReturnNotReady;
        if (!IOLockTryLock(lock)) return kIOReturnBusy;
        auto pci=OSDynamicCast(IOPCIDevice,getProvider());
        if (!offline && !isInactive() && isOpen(client) && sequence!=UINT64_MAX &&
            pci && !pci->isInactive() && pci->open(this)) {
            auto n=front();
            if (n) {
                Scene out{packet,sequence+1};
#ifdef ORCHARD_SCENE_WARMUP
                const char *status=captureFront(pci,n,true,offline,out);
                // Publish only the fixed driver status, never image data or camera parameters.
                setProperty("FrontCaptureStatus",status);
#else
                captureFront(pci,n,true,offline,out);
#endif
                if (out.good && !offline) { ++sequence; rc=kIOReturnSuccess; }
                n->release();
            }
            pci->close(this);
        }
        IOLockUnlock(lock);
        return rc;
    }
#ifdef ORCHARD_REAR_ID
    IOReturn setProperties(OSObject *request) override {
        if (kauth_getuid()!=0 || IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)
                !=kIOReturnSuccess) return kIOReturnNotPrivileged;
        auto d=OSDynamicCast(OSDictionary,request);
        if (!d || d->getCount()!=1 || d->getObject("ReadRearID")!=kOSBooleanTrue) return kIOReturnBadArgument;
        if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
        IOReturn rc=kIOReturnNotReady;
        if (!offline && !rearBlocked && !isInactive()) {
            if (isOpen()) rc=kIOReturnBusy;
            else {
                const char *state="rear not ready";
                rc=probeRear(this,state,rearBlocked);
                if (!setProperty("RearIDStatus",state)) rc=kIOReturnNoMemory;
            }
        }
        IOLockUnlock(lock);
        return rc;
    }
#else
    IOReturn setProperties(OSObject *) override { return kIOReturnUnsupported; }
#endif
    void stop(IOService *p) override {
        if (lock) { IOLockLock(lock); offline=true; removeProperty("FrontSceneABI"); IOLockUnlock(lock); }
        IOService::stop(p);
    }
    void free() override { if (lock) IOLockFree(lock); IOService::free(); }
};
OSDefineMetaClassAndStructors(OrchardFrontVideo,IOService)

class OrchardFrontVideoClient : public IOUserClient {
    OSDeclareDefaultStructors(OrchardFrontVideoClient)
    task_t owner=nullptr;
public:
    bool initWithTask(task_t task,void *token,UInt32 type,OSDictionary *props) override {
        if (type || !signedCamera(task) || !IOUserClient::initWithTask(task,token,type)) return false;
        task_reference(task); owner=task;
        return setProperty(kIOUserClientEntitlementsKey,"com.apple.security.app-sandbox") &&
               setProperty(kIOUserClientDefaultLockingKey,kOSBooleanTrue) &&
               setProperty(kIOUserClientDefaultLockingSingleThreadExternalMethodKey,kOSBooleanTrue);
    }
    bool start(IOService *p) override {
        return OSDynamicCast(OrchardFrontVideo,p) && IOUserClient::start(p) && p->open(this);
    }
    IOReturn externalMethod(uint32_t selector,IOExternalMethodArguments *a,
                            IOExternalMethodDispatch *,OSObject *,void *) override {
        if (!signedCamera(owner)) return kIOReturnNotPrivileged;
        if (!a || selector!=OCFrontReadScene || a->selector!=selector ||
            a->asyncWakePort || a->asyncReferenceCount || a->scalarInputCount || a->scalarOutputCount ||
            a->structureInputSize || a->structureInputDescriptor || a->structureOutputSize ||
            a->structureVariableOutputData || !a->structureOutputDescriptor ||
            a->structureOutputDescriptorSize!=sizeof(OCFrontPacket)) return kIOReturnBadArgument;
        a->structureOutputDescriptorSize=0;
        auto output=a->structureOutputDescriptor;
        if (output->getLength()!=sizeof(OCFrontPacket) || output->getDirection()!=kIODirectionIn)
            return kIOReturnBadArgument;
        auto camera=OSDynamicCast(OrchardFrontVideo,getProvider());
        if (!camera || isInactive()) return kIOReturnNotOpen;
        auto packet=static_cast<OCFrontPacket *>(IOMallocZero(sizeof(OCFrontPacket)));
        if (!packet) return kIOReturnNoMemory;
        IOReturn rc=output->prepare(kIODirectionIn);
        if (rc==kIOReturnSuccess) {
            rc=camera->readScene(this,*packet);
            if (rc==kIOReturnSuccess && (!signedCamera(owner) || isInactive())) rc=kIOReturnNotPrivileged;
            if (rc==kIOReturnSuccess && output->writeBytes(0,packet,sizeof(*packet))!=sizeof(*packet))
                rc=kIOReturnUnderrun;
            IOReturn done=output->complete(kIODirectionIn);
            if (rc==kIOReturnSuccess) rc=done;
            if (rc==kIOReturnSuccess) a->structureOutputDescriptorSize=sizeof(*packet);
        }
        bzero(packet,sizeof(*packet)); IOFree(packet,sizeof(*packet));
        return rc;
    }
    IOReturn clientClose() override { terminate(); return kIOReturnSuccess; }
    void stop(IOService *p) override { if (p->isOpen(this)) p->close(this); IOUserClient::stop(p); }
    void free() override { if (owner) task_deallocate(owner); IOUserClient::free(); }
};
OSDefineMetaClassAndStructors(OrchardFrontVideoClient,IOUserClient)
