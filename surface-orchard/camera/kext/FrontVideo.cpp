// One synchronous front-sensor exposure for the provisioned CMIO extension only.
#include "FrontExposure.hpp"
#include "FrontScenePacket.hpp"
#ifdef ORCHARD_INDEPENDENT_IR
#if !defined(ORCHARD_INDEPENDENT_VIDEO) || !defined(ORCHARD_MAPPED_VIDEO) || !defined(ORCHARD_IR_GUARD) || !defined(ORCHARD_IR_PREVIEW) || !defined(ORCHARD_PHYSICAL_GPIO)
#error Passive access requires independent mapped video and the physical white indicator
#endif
#endif
#ifdef ORCHARD_MAPPED_VIDEO
#ifndef ORCHARD_IR_PREVIEW
#error The mapped video experiment requires the passive IR preview build
#endif
#include "CameraMapper.hpp"
#include "TrialPeers.hpp"
#include <libkern/version.h>
#endif
#ifdef ORCHARD_REAR_ID
#include "RearID.hpp"
#ifdef ORCHARD_IR_ID
#ifndef ORCHARD_REAR_LIVE
#error IR identification requires the dual camera build
#endif
#include "InfraredID.hpp"
#ifdef ORCHARD_IR_PATTERN
#include "InfraredTrial.hpp"
#endif
#endif
#endif
#include <IOKit/IODMACommand.h>
#ifdef ORCHARD_VIDEO_LIVE
#include "FrontLive.hpp"
#endif
#ifdef ORCHARD_REAR_BARS
#include "RearBars.hpp"
#endif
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
#ifdef ORCHARD_VIDEO_BURST
    bool wide=false;
    OCFrontBurst *burst=nullptr;
    const char *collectBatch(const oc_cio2_frame *frames,const oc_cio2 &ring,unsigned w,unsigned h) {
        for (unsigned i=0;i<OCFrontCount;++i) {
            if (i && (frames[i].slot<=frames[i-1].slot || frames[i].t_us<=frames[i-1].t_us))
                return "invalid burst order";
            Scene part{burst->frames[i],seq+i};
            const char *state=part.collect(frames[i],ring,w,h);
            if (!part.good || !frontHasPayload(part.packet)) return state;
        }
        good=true;
        return "complete burst";
    }
#endif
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
#ifdef ORCHARD_IR_ID
    bool infraredUsed=false;
#ifdef ORCHARD_IR_GUARD
    bool indicatorUsed=false,indicatorCycled=false;
#ifdef ORCHARD_IR_PATTERN
    bool patternReady=false;
    uint64_t standbyTime=0;
#ifdef ORCHARD_IR_PREVIEW
    orchard::infrared::Preview preview;
    bool previewPending=false;
#endif
    void cancelPattern() {
#ifdef ORCHARD_IR_PREVIEW
        preview.cancel();
        removeProperty("InfraredPreviewDeadlineUS");
        if (previewPending) setProperty("InfraredPreviewStatus","expired");
        previewPending=false;
#endif
        indicatorCycled=false;
        if (patternReady) setProperty("InfraredPatternStatus","expired");
        patternReady=false;
    }
#endif
#endif
#endif
    bool offline=false;
    uint64_t sequence=0;
#if defined(ORCHARD_REAR_ID) && !defined(ORCHARD_REAR_LIVE)
    bool rearBlocked=false;
#endif
#ifdef ORCHARD_REAR_BARS
    bool patternUsed=false;
#endif
#ifdef ORCHARD_VIDEO_BURST
    bool wide=false;
#endif
#ifdef ORCHARD_VIDEO_LIVE
    LiveDevice live;
#if defined(ORCHARD_NATIVE_FIELD) && !defined(ORCHARD_REAR_LIVE)
    orchard::Field field=orchard::Field::wide;
#else
    orchard::Field field=orchard::Field::full;
#endif
    IOUserClient *streamOwner=nullptr;
    IOWorkLoop *loop=nullptr;
    IOTimerEventSource *timer=nullptr;
    IONotifier *power=nullptr;
    uint64_t expires=0;
    bool sleeping=false,attached=false;
#ifdef ORCHARD_MAPPED_VIDEO
#include "CameraGate.inc"
#endif
#if defined(ORCHARD_IR_GUARD) && !defined(ORCHARD_INDEPENDENT_IR)
    bool infraredReady() const { return !offline; }
    bool &infraredInterlock() { return offline; }
    IOReturn endInfrared(IOReturn result) { return result; }
#endif

    const char *captureKey() const {
#ifdef ORCHARD_REAR_LIVE
        if (live.rearMode) return "RearCaptureStatus";
#endif
        return "FrontCaptureStatus";
    }

    void finish(const char *status) {
        if (!live.end(this)) {
            offline=true; status="stream shutdown unconfirmed";
#ifdef ORCHARD_STATION_VIDEO
            expireMaps();
            setProperty("OrchardCameraMapState","blocked");
#endif
        }
        expires=0;
        setProperty(captureKey(),status);
    }
    static void expire(OSObject *owner,IOTimerEventSource *timer) {
        auto s=static_cast<OrchardFrontVideo *>(owner);
        IOLockLock(s->lock);
        if (s->expires) {
            if (oc_now_us()>=s->expires || timer->setTimeoutMS(100)!=kIOReturnSuccess)
                s->finish("stream idle timeout");
        }
        IOLockUnlock(s->lock);
    }
    static IOReturn powerChange(void *target,void *,UInt32 msg,IOService *,void *,vm_size_t) {
        auto s=static_cast<OrchardFrontVideo *>(target);
#ifdef ORCHARD_MAPPED_VIDEO
        if (msg==kIOMessageSystemWillSleep || msg==kIOMessageSystemWillPowerOff ||
            msg==kIOMessageSystemWillRestart) s->expireMaps();
#endif
        IOLockLock(s->lock);
        if (msg==kIOMessageSystemWillSleep || msg==kIOMessageSystemWillPowerOff ||
            msg==kIOMessageSystemWillRestart) {
            s->sleeping=true;
#ifdef ORCHARD_MAPPED_VIDEO
            s->offline=true;
            s->setProperty("OrchardCameraMapState","expired");
#endif
#ifdef ORCHARD_IR_PATTERN
            s->cancelPattern();
#endif
            if (s->live.pci) s->finish("stream stopped for power transition");
        } else if (msg==kIOMessageSystemHasPoweredOn || msg==kIOMessageSystemWillNotSleep)
            s->sleeping=false;
        IOLockUnlock(s->lock);
        return kIOReturnSuccess;
    }
    void detachObservers() {
        if (power) { power->remove(); power=nullptr; }
        if (attached) {
            timer->cancelTimeout();
            loop->removeEventSource(timer);
            attached=false;
        }
        OSSafeReleaseNULL(timer);
        OSSafeReleaseNULL(loop);
    }
#endif
public:
#ifdef ORCHARD_IR_PREVIEW
    IOReturn readInfrared(IOUserClient *client,OCInfraredPacket &packet) {
        if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
        IOReturn rc=kIOReturnNotReady;
#ifdef ORCHARD_INDEPENDENT_IR
        // No PCI access, or ticket consumption, for an unapproved read.
        if (!previewPending || !preview.deadline() || !isOpen(client)) {
            IOLockUnlock(lock);
            return rc;
        }
#endif
        if (infraredReady() && !sleeping && !isInactive() && isOpen(client) && !streamOwner && !live.pci &&
            sequence<UINT64_MAX && previewPending) {
            previewPending=false;
            removeProperty("InfraredPreviewDeadlineUS");
            const char *state="expired";
            if (preview.take(oc_now_us()) && setProperty("InfraredPreviewStatus","consumed")) {
                rc=testIRPattern(this,OSDynamicCast(IOPCIDevice,getProvider()),state,infraredInterlock(),
#ifdef ORCHARD_MAPPED_VIDEO
                                 mapEpoch,
#endif
                                 &packet,++sequence);
                rc=endInfrared(rc);
                if (!rc && !oc_ir_preview_valid(&packet,sizeof(packet),oc_now_us()*1000))
                    rc=kIOReturnBadMessageID;
            }
            if (!setProperty("InfraredPreviewStatus",state)) rc=kIOReturnNoMemory;
        }
        IOLockUnlock(lock);
        return rc;
    }
#endif
#ifdef ORCHARD_VIDEO_LIVE
#ifdef ORCHARD_REAR_LIVE
    template<class Packet>
    IOReturn readLive(IOUserClient *client,Packet &packet) {
        constexpr bool rear=__is_same(Packet,OCRearPacket);
        static_assert(rear || __is_same(Packet,OCFrontPacket), "unexpected scene packet");
#else
    IOReturn readLive(IOUserClient *client,OCFrontPacket &packet) {
#endif
        if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
        IOReturn rc=kIOReturnNotReady;
#ifdef ORCHARD_STATION_VIDEO
#ifdef ORCHARD_INDEPENDENT_VIDEO
        if (!streamOwner && isOpen(client) && !prepareColor()) {
            IOLockUnlock(lock);
            return kIOReturnNotReady;
        }
#endif
        if (!videoPermitted() && streamOwner==client && live.pci) finish("station mapping changed");
        if (videoPermitted() && !sleeping && !isInactive() && isOpen(client) && sequence<UINT64_MAX &&
#else
        if (!offline && !sleeping && !isInactive() && isOpen(client) && sequence<UINT64_MAX &&
#endif
            (!streamOwner || (streamOwner==client && expires))) {
            const char *error=nullptr;
            if (!streamOwner) {
                streamOwner=client;
#ifdef ORCHARD_IR_PATTERN
                cancelPattern();
#endif
#ifdef ORCHARD_REAR_LIVE
                live.rearMode=rear;
#endif
                error=live.begin(this,OSDynamicCast(IOPCIDevice,getProvider()),field);
            } else if (oc_now_us()>=expires) error="stream idle timeout";
            if (!error) error=live.next(packet,sequence+1);
#ifdef ORCHARD_STATION_VIDEO
            if (!error && !videoPermitted()) error="station mapping changed";
#endif
            if (!error && !expires && timer->setTimeoutMS(100)!=kIOReturnSuccess)
                error="watchdog unavailable";
            if (error) finish(error);
            else {
                if (!expires) setProperty(captureKey(),"streaming");
                expires=oc_now_us()+300000;
                ++sequence;
                rc=kIOReturnSuccess;
            }
        }
        IOLockUnlock(lock);
        return rc;
    }
    void endClient(IOUserClient *client) {
        IOLockLock(lock);
        if (streamOwner==client) {
            if (live.pci) finish("stream stopped");
            streamOwner=nullptr;
        }
        IOLockUnlock(lock);
    }
#endif
    bool start(IOService *provider) override {
        auto pci=OSDynamicCast(IOPCIDevice,provider);
#ifdef ORCHARD_MAPPED_VIDEO
        auto root=IORegistryEntry::getRegistryRoot();
        if (!root || version_major!=24 || version_minor!=6 || version_revision!=0 ||
            !orchard::fusion::same(*root,"OS Build Version","24G720") || !pci ||
            !orchard::fusion::mark(*pci,"orchard,cio2-mapped") ||
#ifdef ORCHARD_INDEPENDENT_VIDEO
            !orchard::fusion::mark(*pci,"orchard,independent-video") ||
#ifdef ORCHARD_INDEPENDENT_IR
            !orchard::fusion::mark(*pci,"orchard,independent-passive") ||
            !setProperty("OrchardInfraredPolicy","passive-once-v1") ||
#endif
            pci->getProperty("orchard,station-video") ||
#elif defined(ORCHARD_STATION_VIDEO)
            !orchard::fusion::mark(*pci,"orchard,station-video") ||
#endif
#ifdef ORCHARD_IR_EXPIRED_SEAL
            !orchard::fusion::mark(*pci,"orchard,cio2-expired-seal") ||
#endif
            pci->getProperty("orchard,lab-trial") ||
            getProperty("IOPCIUseDeviceMapper")!=kOSBooleanTrue ||
#ifdef ORCHARD_INDEPENDENT_VIDEO
            !setProperty("OrchardBootPolicy","independent-video-v1") ||
            !setProperty("OrchardCameraMapState","rgb-on-demand")) return false;
#else
            !setProperty("OrchardCameraMapState","waiting-for-local-request")) return false;
#endif
        offline=true;
        live.generation=&mapEpoch;
#endif
        const UInt8 one=1;
        auto marker=pci ? OSDynamicCast(OSData,pci->getProperty("orchard,front-scene-trial")) : nullptr;
        if (!orchardFrontTeam[0] || !marker || !marker->isEqualTo(&one,1) ||
            pci->getBusNumber()!=0 || pci->getDeviceNumber()!=20 || pci->getFunctionNumber()!=3 ||
            pci->configRead32(0)!=0x9d328086 || !IOService::start(pci)) return false;
        lock=IOLockAlloc();
        if (!lock || !setProperty("FrontSceneABI",OC_FRONT_VERSION,32)) return false;
#ifdef ORCHARD_IR_ID
        if (!setProperty("InfraredIDStatus","idle")) return false;
#ifdef ORCHARD_IR_GUARD
        if (!setProperty("InfraredLightStatus","idle")) return false;
#ifdef ORCHARD_IR_PATTERN
        if (!setProperty("InfraredPatternStatus","locked")) return false;
#ifdef ORCHARD_IR_PREVIEW
        auto opt=OSDynamicCast(OSData,pci->getProperty("orchard,passive-preview"));
        if (!opt || !opt->isEqualTo(&one,1) ||
            !setProperty("InfraredPreviewABI",OC_IR_VERSION,32) ||
            !setProperty("InfraredPreviewStatus","locked")) return false;
#endif
#endif
#endif
#endif
#ifdef ORCHARD_VIDEO_BURST
        if (!setProperty("FrontBurstCount",OCFrontCount,32) || !setProperty("FrontField","standard")) return false;
#endif
#if defined(ORCHARD_REAR_ID) && !defined(ORCHARD_REAR_LIVE)
        if (!setProperty("RearIDStatus","idle")) return false;
#endif
#ifdef ORCHARD_REAR_BARS
        if (!setProperty("RearPatternStatus","idle")) return false;
#endif
#ifdef ORCHARD_PACKED_FIELD
        if (!setProperty("FrontPackedField",kOSBooleanTrue)) return false;
#endif
#ifdef ORCHARD_SCENE_WARMUP
        if (!setProperty("FrontSceneWarmup",ORCHARD_SCENE_WARMUP,32) ||
            !setProperty("FrontCaptureStatus","idle")) return false;
#endif
#ifdef ORCHARD_VIDEO_LIVE
#ifdef ORCHARD_REAR_LIVE
        if (!setProperty("RearSceneABI",OC_REAR_VERSION,32) ||
            !setProperty("RearContinuousRate",OCRearRate,32) || !setProperty("RearCaptureStatus","idle") ||
            !setProperty("FrontContinuousRate",OCFrontLiveRate,32) ||
            !setProperty("FrontNativeField",kOSBooleanTrue) || !setProperty("FrontField","full"))
#elif defined(ORCHARD_NATIVE_FIELD)
        if (!setProperty("FrontContinuousRate",OCFrontLiveRate,32) ||
            !setProperty("FrontNativeField",kOSBooleanTrue) || !setProperty("FrontField","wide"))
#else
        if (!setProperty("FrontContinuousRate",OCFrontLiveRate,32) || !setProperty("FrontField","full"))
#endif
            return false;
        loop=IOWorkLoop::workLoop();
        timer=IOTimerEventSource::timerEventSource(this,expire);
        if (loop && timer) attached=loop->addEventSource(timer)==kIOReturnSuccess;
        if (attached) power=registerPrioritySleepWakeInterest(powerChange,this);
        if (!power) { detachObservers(); return false; }
#endif
        registerService();
        return true;
    }
#ifdef ORCHARD_VIDEO_BURST
    IOReturn readScene(IOUserClient *client,OCFrontPacket &packet,OCFrontBurst *burst) {
        const unsigned count=burst ? OCFrontCount : 1;
#else
    IOReturn readScene(IOUserClient *client,OCFrontPacket &packet) {
        constexpr unsigned count=1;
#endif
        IOReturn rc=kIOReturnNotReady;
        if (!IOLockTryLock(lock)) return kIOReturnBusy;
#ifdef ORCHARD_VIDEO_LIVE
        if (sleeping || streamOwner) { IOLockUnlock(lock); return kIOReturnBusy; }
#ifdef ORCHARD_IR_PATTERN
        cancelPattern();
#endif
#endif
        auto pci=OSDynamicCast(IOPCIDevice,getProvider());
        if (!offline && !isInactive() && isOpen(client) && sequence<=UINT64_MAX-count &&
            pci && !pci->isInactive() && pci->open(this)) {
            auto n=front();
            if (n) {
                Scene out{packet,sequence+1};
#ifdef ORCHARD_VIDEO_BURST
                out.burst=burst; out.wide=wide;
#endif
#ifdef ORCHARD_SCENE_WARMUP
                const char *status=captureFront(pci,n,true,offline,out);
                // Publish only the fixed driver status, never image data or camera parameters.
                setProperty("FrontCaptureStatus",status);
#else
                captureFront(pci,n,true,offline,out);
#endif
                if (out.good && !offline) { sequence+=count; rc=kIOReturnSuccess; }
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
#if defined(ORCHARD_MAPPED_VIDEO) && !defined(ORCHARD_INDEPENDENT_VIDEO)
        if (d && d->getCount()==1) {
            if (d->getObject("CheckCIO2HostMapping")==kOSBooleanTrue) return mapRequest(false);
            if (d->getObject("SealCIO2Trial")==kOSBooleanTrue) return mapRequest(true);
#ifdef ORCHARD_STATION_VIDEO
            if (d->getObject("EnableStationVideo")==kOSBooleanTrue) return resumeColor();
#endif
        }
#endif
#ifdef ORCHARD_IR_ID
#ifdef ORCHARD_IR_GUARD
        const bool pulse=d && d->getCount()==1 && d->getObject("TestIRWhiteIndicator")==kOSBooleanTrue;
        if (pulse || (d && d->getCount()==1 && d->getObject("CheckStandbyAfterWhiteLight")==kOSBooleanTrue)) {
            if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
            IOReturn rc=kIOReturnNotReady;
#ifdef ORCHARD_INDEPENDENT_IR
            if (!pulse && !recentIndicator(oc_now_us())) {
                indicatorCycled=false;
                IOLockUnlock(lock);
                return kIOReturnNotReady;
            }
            if (pulse && !indicatorUsed && !infraredUsed && !isOpen() && !streamOwner &&
                !live.pci && !preparePassive()) {
                IOLockUnlock(lock);
                return kIOReturnNotReady;
            }
#endif
            if (infraredReady() && !sleeping && !isInactive() && !infraredUsed &&
                (pulse ? !indicatorUsed : indicatorCycled)) {
                if (isOpen() || streamOwner || live.pci) rc=kIOReturnBusy;
                else {
                    if (pulse) indicatorUsed=true;
                    else infraredUsed=true;
                    const char *state="IR unavailable";
                    rc=endInfrared(checkInfrared(this,state,infraredInterlock(),pulse));
                    if (!setProperty(pulse ? "InfraredLightStatus" : "InfraredIDStatus",state))
                        rc=kIOReturnNoMemory;
                    indicatorCycled=pulse && rc==kIOReturnSuccess;
#ifdef ORCHARD_INDEPENDENT_IR
                    if (indicatorCycled) pulseAt=oc_now_us();
#endif
#ifdef ORCHARD_IR_PATTERN
                    if (!pulse && rc==kIOReturnSuccess) {
                        standbyTime=oc_now_us();
                        patternReady=setProperty("InfraredPatternStatus","awaiting local request");
                        if (!patternReady) rc=kIOReturnNoMemory;
                    }
#endif
                }
            }
            IOLockUnlock(lock);
            return rc;
        }
#ifdef ORCHARD_IR_PATTERN
        if (d && d->getCount()==1 && d->getObject("TestIRVerticalPattern")==kOSBooleanTrue) {
            if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
            IOReturn rc=kIOReturnNotReady;
            if (infraredReady() && !sleeping && !isInactive() && indicatorUsed && infraredUsed && patternReady) {
                const auto now=oc_now_us();
                if (!standbyTime || now<standbyTime || now-standbyTime>=60000000) cancelPattern();
                else if (isOpen() || streamOwner || live.pci) rc=kIOReturnBusy;
                else {
                    patternReady=false;
                    const char *state="IR test unavailable";
                    rc=testIRPattern(this,OSDynamicCast(IOPCIDevice,getProvider()),state,infraredInterlock()
#ifdef ORCHARD_MAPPED_VIDEO
                                     ,mapEpoch
#endif
                                     );
                    rc=endInfrared(rc);
                    if (!setProperty("InfraredPatternStatus",state)) rc=kIOReturnNoMemory;
#ifdef ORCHARD_IR_PREVIEW
                    if (!rc && infraredReady()) {
                        previewPending=preview.pattern(oc_now_us()) && setProperty("InfraredPreviewStatus","tested");
                        if (!previewPending) { preview.cancel(); rc=kIOReturnNoMemory; }
                    }
#endif
                }
            }
            IOLockUnlock(lock);
            return rc;
        }
#ifdef ORCHARD_IR_PREVIEW
        // Local explicit authorization does not start or open a camera.
        if (d && d->getCount()==1 && d->getObject("PermitOnePassivePreview")==kOSBooleanTrue) {
            if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
            IOReturn rc=kIOReturnNotReady;
            if (infraredReady() && !sleeping && !isInactive() && !isOpen() && !streamOwner && !live.pci &&
                previewPending && preview.arm(oc_now_us())) {
                if (setProperty("InfraredPreviewDeadlineUS",preview.deadline(),64) &&
                    setProperty("InfraredPreviewStatus","armed")) rc=kIOReturnSuccess;
                else { cancelPattern(); rc=kIOReturnNoMemory; }
            }
            IOLockUnlock(lock);
            return rc;
        }
#endif
#endif
#else
        if (d && d->getCount()==1 && d->getObject("ReadInfraredID")==kOSBooleanTrue) {
            if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
            IOReturn rc=kIOReturnNotReady;
            if (!offline && !sleeping && !isInactive() && !infraredUsed) {
                if (isOpen() || streamOwner || live.pci) rc=kIOReturnBusy;
                else {
                    infraredUsed=true;
                    const char *state="IR unavailable";
                    rc=probeInfrared(this,state,offline);
                    if (!setProperty("InfraredIDStatus",state)) rc=kIOReturnNoMemory;
                }
            }
            IOLockUnlock(lock);
            return rc;
        }
#endif
#endif
#ifdef ORCHARD_REAR_BARS
        if (d && d->getCount()==1 && d->getObject("TestRearBars")==kOSBooleanTrue) {
            if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
            IOReturn rc=kIOReturnNotReady;
            if (!offline && !sleeping && !isInactive() && !rearBlocked && !patternUsed) {
                if (isOpen() || streamOwner || live.pci) rc=kIOReturnBusy;
                else {
                    patternUsed=true;
                    const char *state="rear unavailable";
                    rc=testRearBars(this,OSDynamicCast(IOPCIDevice,getProvider()),state,offline);
                    if (!setProperty("RearPatternStatus",state)) rc=kIOReturnNoMemory;
                }
            }
            IOLockUnlock(lock);
            return rc;
        }
#endif
#ifdef ORCHARD_VIDEO_LIVE
        if (d && d->getCount()==1 && d->getObject("FrontFull")==kOSBooleanTrue) {
            if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
            IOReturn rc=kIOReturnBusy;
            if (!offline && !isInactive() && !isOpen() && setProperty("FrontField","full")) {
                field=orchard::Field::full;
                wide=false;
                rc=kIOReturnSuccess;
            }
            IOLockUnlock(lock);
            return rc;
        }
#endif
#ifdef ORCHARD_VIDEO_BURST
        if (d && d->getCount()==1 && d->getObject("FrontWide")) {
            auto mode=d->getObject("FrontWide");
            if (mode!=kOSBooleanTrue && mode!=kOSBooleanFalse) return kIOReturnBadArgument;
            if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
            IOReturn rc=kIOReturnBusy;
            if (!offline && !isInactive() && !isOpen() &&
                setProperty("FrontField",mode==kOSBooleanTrue ? "wide" : "standard")) {
                wide=mode==kOSBooleanTrue; rc=kIOReturnSuccess;
#ifdef ORCHARD_VIDEO_LIVE
                field=wide ? orchard::Field::wide : orchard::Field::standard;
#endif
            }
            IOLockUnlock(lock); return rc;
        }
#endif
#ifdef ORCHARD_REAR_LIVE
        // No rear diagnostic sensor operations in the scene build.
        return kIOReturnUnsupported;
#else
        if (!d || d->getCount()!=1 || d->getObject("ReadRearID")!=kOSBooleanTrue) return kIOReturnBadArgument;
        if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
        IOReturn rc=kIOReturnNotReady;
        if (!offline && !rearBlocked && !isInactive()) {
#ifdef ORCHARD_VIDEO_LIVE
            if (sleeping) rc=kIOReturnNotReady;
            else
#endif
            if (isOpen()) rc=kIOReturnBusy;
            else {
                const char *state="rear not ready";
                rc=probeRear(this,state,rearBlocked);
                if (!setProperty("RearIDStatus",state)) rc=kIOReturnNoMemory;
            }
        }
        IOLockUnlock(lock);
        return rc;
#endif
    }
#else
    IOReturn setProperties(OSObject *) override { return kIOReturnUnsupported; }
#endif
    void stop(IOService *p) override {
#ifdef ORCHARD_MAPPED_VIDEO
        expireMaps();
        setProperty("OrchardCameraMapState","expired");
#endif
#ifdef ORCHARD_VIDEO_LIVE
        if (lock) {
            IOLockLock(lock);
            offline=true;
#ifdef ORCHARD_IR_PREVIEW
            cancelPattern();
            removeProperty("InfraredPreviewABI");
#endif
            if (live.pci) finish("service stopped");
#if defined(ORCHARD_STATION_VIDEO) && !defined(ORCHARD_INDEPENDENT_VIDEO)
            live.station=nullptr;
            stationVideo.drop();
#endif
            streamOwner=nullptr;
            IOLockUnlock(lock);
        }
        detachObservers();
#endif
        if (lock) { IOLockLock(lock); offline=true; removeProperty("FrontSceneABI"); IOLockUnlock(lock); }
        IOService::stop(p);
    }
    void free() override { if (lock) IOLockFree(lock); IOService::free(); }
};
OSDefineMetaClassAndStructors(OrchardFrontVideo,IOService)

class OrchardFrontVideoClient : public IOUserClient {
    OSDeclareDefaultStructors(OrchardFrontVideoClient)
    task_t owner=nullptr;
#ifdef ORCHARD_IR_PREVIEW
    bool infrared=false;
#endif
#ifdef ORCHARD_REAR_LIVE
    bool rear=false;
#endif
public:
    bool initWithTask(task_t task,void *token,UInt32 type,OSDictionary *props) override {
#ifdef ORCHARD_REAR_LIVE
#ifdef ORCHARD_IR_PREVIEW
        infrared=type==OCIRConnection;
        if (!infrared && type!=0 && type!=OCRearConnection) return false;
#else
        if (type!=0 && type!=OCRearConnection) return false;
#endif
        rear=type==OCRearConnection;
        if (!signedCamera(task) || !IOUserClient::initWithTask(task,token,type)) return false;
#else
        if (type || !signedCamera(task) || !IOUserClient::initWithTask(task,token,type)) return false;
#endif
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
#ifdef ORCHARD_REAR_LIVE
#ifdef ORCHARD_IR_PREVIEW
        const uint32_t expected=infrared ? uint32_t(OCIRReadPreview) :
            (rear ? uint32_t(OCRearReadLive) : uint32_t(OCFrontReadLive));
        if (selector!=expected) return kIOReturnBadArgument;
        const uint32_t bytes=infrared ? sizeof(OCInfraredPacket) :
            (rear ? sizeof(OCRearPacket) : sizeof(OCFrontPacket));
#else
        // The two live selectors cannot be exchanged, even on a shared task.
        if (selector!=(rear ? uint32_t(OCRearReadLive) : uint32_t(OCFrontReadLive)))
            return kIOReturnBadArgument;
        const uint32_t bytes=rear ? sizeof(OCRearPacket) : sizeof(OCFrontPacket);
#endif
#elif defined(ORCHARD_VIDEO_BURST)
        const bool burst=selector==OCFrontReadBurst;
#ifdef ORCHARD_VIDEO_LIVE
        if (selector!=OCFrontReadScene && !burst && selector!=OCFrontReadLive) return kIOReturnBadArgument;
#else
        if (selector!=OCFrontReadScene && !burst) return kIOReturnBadArgument;
#endif
        const uint32_t bytes=burst ? sizeof(OCFrontBurst) : sizeof(OCFrontPacket);
#else
        if (selector!=OCFrontReadScene) return kIOReturnBadArgument;
        constexpr size_t bytes=sizeof(OCFrontPacket);
#endif
        if (!a || a->selector!=selector ||
            a->asyncWakePort || a->asyncReferenceCount || a->scalarInputCount || a->scalarOutputCount ||
            a->structureInputSize || a->structureInputDescriptor || a->structureOutputSize ||
            a->structureVariableOutputData || !a->structureOutputDescriptor ||
            a->structureOutputDescriptorSize!=bytes) return kIOReturnBadArgument;
        a->structureOutputDescriptorSize=0;
        auto output=a->structureOutputDescriptor;
        if (output->getLength()!=bytes || output->getDirection()!=kIODirectionIn)
            return kIOReturnBadArgument;
        auto camera=OSDynamicCast(OrchardFrontVideo,getProvider());
        if (!camera || isInactive()) return kIOReturnNotOpen;
        auto packet=static_cast<OCFrontPacket *>(IOMallocZero(bytes));
        if (!packet) return kIOReturnNoMemory;
        IOReturn rc=output->prepare(kIODirectionIn);
        if (rc==kIOReturnSuccess) {
#ifdef ORCHARD_REAR_LIVE
#ifdef ORCHARD_IR_PREVIEW
            if (infrared) rc=camera->readInfrared(this,*reinterpret_cast<OCInfraredPacket *>(packet));
            else
#endif
            rc=rear ? camera->readLive(this,*reinterpret_cast<OCRearPacket *>(packet)) :
                      camera->readLive(this,*packet);
#elif defined(ORCHARD_VIDEO_BURST)
#ifdef ORCHARD_VIDEO_LIVE
            if (selector==OCFrontReadLive) rc=camera->readLive(this,*packet);
            else
#endif
            rc=camera->readScene(this,*packet,burst ? reinterpret_cast<OCFrontBurst *>(packet) : nullptr);
#else
            rc=camera->readScene(this,*packet);
#endif
            if (rc==kIOReturnSuccess && (!signedCamera(owner) || isInactive())) rc=kIOReturnNotPrivileged;
            if (rc==kIOReturnSuccess && output->writeBytes(0,packet,bytes)!=bytes)
                rc=kIOReturnUnderrun;
            IOReturn done=output->complete(kIODirectionIn);
            if (rc==kIOReturnSuccess) rc=done;
            if (rc==kIOReturnSuccess) a->structureOutputDescriptorSize=bytes;
        }
        bzero(packet,bytes); IOFree(packet,bytes);
        return rc;
    }
#ifdef ORCHARD_VIDEO_LIVE
    IOReturn clientClose() override {
        if (auto camera=OSDynamicCast(OrchardFrontVideo,getProvider())) camera->endClient(this);
        terminate();
        return kIOReturnSuccess;
    }
    void stop(IOService *p) override {
        if (auto camera=OSDynamicCast(OrchardFrontVideo,p)) camera->endClient(this);
        if (p->isOpen(this)) p->close(this);
        IOUserClient::stop(p);
    }
#else
    IOReturn clientClose() override { terminate(); return kIOReturnSuccess; }
    void stop(IOService *p) override { if (p->isOpen(this)) p->close(this); IOUserClient::stop(p); }
#endif
    void free() override { if (owner) task_deallocate(owner); IOUserClient::free(); }
};
OSDefineMetaClassAndStructors(OrchardFrontVideoClient,IOUserClient)
