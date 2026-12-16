// SPDX-License-Identifier: GPL-2.0-only
// One transition per attended invocation. No capture, upload or device register access.
#define ORCHARD_CAPACITY_ONLY
#define ORCHARD_INVENTORY_ONLY
#include "../gpu/gp106/RequestEnvironment.h"
#ifdef ORCHARD_BOARD_WINDOW
#include "GpuHandoff.h"
#endif
#include "ServiceAbsence.h"

typedef enum { blocked, gpuWaiting, cameraWaiting, cameraReady, radioWaiting, radioReady } Phase;

static bool camerasIdle(void) {
    return serviceAbsent("OrchardCamera") && serviceAbsent("OrchardCameraUserClient") &&
           serviceAbsent("OrchardFrontVideoClient");
}

static bool endpoint(io_service_t service,NSString *addr,NSArray *markers) {
    io_service_t p=0;
    if (IORegistryEntryGetParentEntry(service,kIOServicePlane,&p)!=KERN_SUCCESS) return false;
    const unsigned char one=1;
    NSData *byte=[NSData dataWithBytes:&one length:1];
    bool ok=IOObjectConformsTo(p,"IOPCIDevice") && [property(p,CFSTR("pcidebug")) isEqual:addr] &&
        property(service,CFSTR("IOPCIUseDeviceMapper"))==(__bridge id)kCFBooleanTrue;
    for (NSString *key in markers) ok=ok && [property(p,(__bridge CFStringRef)key) isEqual:byte];
    for (NSString *key in @[@"orchard,station-start",@"orchard,normal-station",@"orchard,8897-map-trial",
                           @"orchard,native-wifi-ready",@"orchard,lab-trial"])
        ok=ok && !property(p,(__bridge CFStringRef)key);
    IOObjectRelease(p);
    return ok;
}

static bool current(const char *kind,io_service_t wanted) {
    io_service_t s=uniqueService(kind);
    bool ok=s && wanted && IOObjectIsEqualTo(s,wanted);
    if (s) IOObjectRelease(s);
    return ok;
}

static Phase phase(io_service_t gpu,io_service_t cam,io_service_t gate) {
    if (!allowedBoot() || !recordedTable() || !fallbackReady() ||
        !current("OrchardGP106Qualification",gpu) || !current("OrchardFrontVideo",cam) ||
        !current("OrchardNativeGate",gate) || !camerasIdle() ||
        !serviceAbsent("OrchardRadioQualification") || !serviceAbsent("MarvellW8897Controller") ||
        !endpoint(cam,@"0:20:3",@[@"orchard,front-scene-trial",@"orchard,passive-preview",
                                   @"orchard,cio2-mapped"]) ||
        !endpoint(gate,@"1:0:0",@[@"orchard,native-wifi-trial",@"orchard,station-mapped",
                                   @"orchard,station-clock",@"orchard,fusion"]) ||
        ![property(gate,CFSTR("OrchardNativeRevision")) isEqual:@"binding-18"] ||
        ![property(gate,CFSTR("OrchardNativeState")) isEqual:@"waiting"] ||
        property(gate,CFSTR("OrchardClassMismatch"))) return blocked;
    QualificationReport result=snapshot(gpu);
    id a=property(cam,CFSTR("OrchardCameraMapState"));
    id b=property(gate,CFSTR("OrchardRadioMapState"));
    bool idle=[b isEqual:@"waiting-for-local-request"];
    if (result==Stop) return blocked;
#ifdef ORCHARD_BOARD_WINDOW
    if ([a isEqual:@"waiting-for-local-request"] && idle)
        return gpuFinished(result) ? cameraWaiting : gpuWaiting;
    if (!gpuFinished(result)) return blocked;
#else
    if ([a isEqual:@"waiting-for-local-request"] && idle)
        return (result==Released || result==InitNeeded || result==UnknownEngines) ? cameraWaiting : gpuWaiting;
    if (result!=Released && result!=InitNeeded && result!=UnknownEngines) return blocked;
#endif
    if ([a isEqual:@"host-checked-and-released"] && idle) return cameraReady;
    if (![a isEqual:@"sealed"]) return blocked;
    if (idle) return radioWaiting;
    return [b isEqual:@"host-span-checked-and-released"] ? radioReady : blocked;
}

#ifdef ORCHARD_READ_ONLY_DIAGNOSTICS
// Keep the read-only build free of the property setter and of any request arguments.
static int run(io_service_t gpu,io_service_t cam,io_service_t gate,const char *arg) {
    if (arg) return 2;
    bool ready=true;
#define EXPECT(label, condition) do { if (!(condition)) { puts("Not confirmed: " label); ready=false; } } while (0)
    EXPECT("build, power and mapper",allowedBoot());
    EXPECT("DMAR",recordedTable());
    EXPECT("panel and independent link",fallbackReady());
    EXPECT("GPU service",current("OrchardGP106Qualification",gpu));
    EXPECT("camera service",current("OrchardFrontVideo",cam));
    EXPECT("radio service",current("OrchardNativeGate",gate));
    EXPECT("no camera clients or legacy service",camerasIdle());
    EXPECT("no radio qualification driver",serviceAbsent("OrchardRadioQualification"));
    EXPECT("no active radio",serviceAbsent("MarvellW8897Controller"));
    EXPECT("camera endpoint",endpoint(cam,@"0:20:3",(@[@"orchard,front-scene-trial",
           @"orchard,passive-preview",@"orchard,cio2-mapped"])));
    EXPECT("radio endpoint",endpoint(gate,@"1:0:0",(@[@"orchard,native-wifi-trial",
           @"orchard,station-mapped",@"orchard,station-clock",@"orchard,fusion"])));
    EXPECT("station revision",[property(gate,CFSTR("OrchardNativeRevision")) isEqual:@"binding-18"]);
    EXPECT("station state",[property(gate,CFSTR("OrchardNativeState")) isEqual:@"waiting"]);
    EXPECT("class compatibility",!property(gate,CFSTR("OrchardClassMismatch")));
    EXPECT("GTX registry snapshot",snapshot(gpu)!=Stop);
    EXPECT("coordinated pre-attach phase",phase(gpu,cam,gate)!=blocked);
#undef EXPECT
    puts("Read-only diagnostics. No request.");
    return ready ? 0 : 77;
}
#else
#ifdef ORCHARD_STATION_VIDEO
static bool stationCamera(io_service_t cam,bool resumed) {
    return endpoint(cam,@"0:20:3",@[@"orchard,front-scene-trial",@"orchard,passive-preview",
        @"orchard,cio2-mapped",@"orchard,cio2-expired-seal",@"orchard,station-video"]) &&
        [property(cam,CFSTR("OrchardCameraMapState")) isEqual:resumed ? @"rgb-ready" : @"sealed"] &&
        !property(cam,CFSTR("InfraredPreviewDeadlineUS"));
}
#endif
static int run(io_service_t gpu,io_service_t cam,io_service_t gate,const char *arg) {
#ifdef ORCHARD_STATION_VIDEO
    const bool resume=arg && !strcmp(arg,"--resume-color");
    const bool resumed=arg && !strcmp(arg,"--check-color");
    if (resume || resumed || (arg && !strcmp(arg,"--check-attached"))) {
#else
    if (arg && !strcmp(arg,"--check-attached")) {
#endif
        io_service_t card=uniqueService("MarvellW8897Controller");
        const QualificationReport state=snapshot(gpu);
#ifdef ORCHARD_BOARD_WINDOW
        bool ok=card && gpuFinished(state) &&
#else
        bool ok=card && (state==Released || state==InitNeeded || state==UnknownEngines) &&
#endif
            recordedTable() && allowedBoot() && fallbackReady() &&
            camerasIdle() && serviceAbsent("OrchardRadioQualification") &&
#ifdef ORCHARD_STATION_VIDEO
            stationCamera(cam,resumed) &&
#else
            [property(cam,CFSTR("OrchardCameraMapState")) isEqual:@"sealed"] &&
#endif
            [property(gate,CFSTR("OrchardNativeRevision")) isEqual:@"binding-18"] &&
            [property(gate,CFSTR("OrchardNativeState")) isEqual:@"matching"] &&
            [property(gate,CFSTR("OrchardRadioMapState")) isEqual:@"host-span-checked-and-released"] &&
            [property(card,CFSTR("OrchardStationMapper")) isEqual:@"device-v1"] &&
            property(card,CFSTR("IOPCIUseDeviceMapper"))==(__bridge id)kCFBooleanTrue &&
            current("OrchardGP106Qualification",gpu) && current("OrchardFrontVideo",cam) &&
            current("OrchardNativeGate",gate) && current("MarvellW8897Controller",card);
#ifdef ORCHARD_STATION_VIDEO
        if (ok && (resume || resumed))
            ok=property(card,CFSTR("OrchardNativePort"))==(__bridge id)kCFBooleanTrue &&
               !property(card,CFSTR("OrchardStationStopped")) && !property(card,CFSTR("OrchardNoticeError"));
        if (ok && resume) {
            ok=geteuid()==0 && isatty(STDIN_FILENO) && allowedBoot() && fallbackReady() && camerasIdle() &&
               stationCamera(cam,false) && current("MarvellW8897Controller",card) &&
               IORegistryEntrySetCFProperty(cam,CFSTR("EnableStationVideo"),kCFBooleanTrue)==KERN_SUCCESS &&
               stationCamera(cam,true) && current("MarvellW8897Controller",card);
            puts(ok ? "Color stream access enabled. No capture; IR remains sealed." :
                      "Color handoff not confirmed. Stop; do not retry.");
        }
#endif
        if (card) IOObjectRelease(card);
        return ok ? 0 : 77;
    }
    Phase before=phase(gpu,cam,gate);
    if (before==blocked) {
        puts("No matching idle fusion session, power, built-in display or independent network.");
        return 77;
    }
    if (!arg) {
        const char *steps[]={"blocked","GTX","camera host","camera","radio host","station attachment"};
        printf("Current phase: %s. No request.\n",steps[before]);
        return 0;
    }
    struct Action { Phase from,to; const char *arg; io_service_t owner; CFStringRef key; };
    const struct Action actions[]={
        {cameraWaiting,cameraReady,"--map-camera",cam,CFSTR("CheckCIO2HostMapping")},
        {cameraReady,radioWaiting,"--seal-camera",cam,CFSTR("SealCIO2Trial")},
        {radioWaiting,radioReady,"--map-radio",gate,CFSTR("Check8897HostMapping")},
        {radioReady,blocked,"--attach",gate,CFSTR("AttachStationV18")}
    };
    for (unsigned i=0;i<sizeof(actions)/sizeof(*actions);++i) {
        const struct Action *a=&actions[i];
        if (strcmp(a->arg,arg)) continue;
        if (before!=a->from || geteuid()!=0 || !isatty(STDIN_FILENO) ||
            phase(gpu,cam,gate)!=before) return 77;
        if (IORegistryEntrySetCFProperty(a->owner,a->key,kCFBooleanTrue)!=KERN_SUCCESS ||
            (a->to!=blocked && phase(gpu,cam,gate)!=a->to)) {
            puts("Unconfirmed transition. Stop, inspect and do not retry.");
            return 1;
        }
        puts(a->to==blocked ? "Requested controller matching only. No firmware upload." :
                              "Transition confirmed. No sensor or firmware request.");
        return 0;
    }
    return 2;
}
#endif

int main(int argc,const char **argv) {
    @autoreleasepool {
        if (argc!=1 && argc!=2) return 2;
        io_service_t gpu=uniqueService("OrchardGP106Qualification");
        io_service_t cam=uniqueService("OrchardFrontVideo");
        io_service_t gate=uniqueService("OrchardNativeGate");
        int rc=gpu && cam && gate ? run(gpu,cam,gate,argc==2 ? argv[1] : NULL) : 77;
        if (gpu) IOObjectRelease(gpu);
        if (cam) IOObjectRelease(cam);
        if (gate) IOObjectRelease(gate);
        return rc;
    }
}
