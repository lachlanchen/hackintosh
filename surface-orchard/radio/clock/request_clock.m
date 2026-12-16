// SPDX-License-Identifier: GPL-2.0-only
// One manual action per invocation. Never load firmware, join or change channels.
#include "../../gpu/gp106/RequestDesktop.h"
#include "../../fusion/ServiceAbsence.h"
#include "StationReport.h"

static NSDictionary *fields(io_service_t service,NSArray<NSString *> *names) {
    NSMutableDictionary *d=[NSMutableDictionary dictionary];
    for (NSString *key in names) {
        id v=property(service,(__bridge CFStringRef)key);
        if (v) d[key]=v;
    }
    return d;
}

static io_service_t parent(io_service_t s) {
    io_service_t p=0;
    return s && IORegistryEntryGetParentEntry(s,kIOServicePlane,&p)==KERN_SUCCESS ? p : 0;
}

static bool hasParent(io_service_t child,io_service_t owner) {
    io_service_t actual=parent(child);
    bool ok=actual && owner && IOObjectIsEqualTo(actual,owner);
    if (actual) IOObjectRelease(actual);
    return ok;
}

static bool ready(io_service_t gate,io_service_t pci,io_service_t card) {
    if (!pci || !gate || !IOObjectConformsTo(pci,"IOPCIDevice") || !hasParent(gate,pci) ||
        !recordedTable() || !allowedBoot() || !fallbackReady() ||
        !serviceAbsent("OrchardRadioQualification") || !serviceAbsent("OrchardFrontVideoClient") ||
        !serviceAbsent("OrchardCameraUserClient") || !serviceAbsent("OrchardCamera")) return false;
    io_service_t again=uniqueService("OrchardNativeGate");
    bool same=again && IOObjectIsEqualTo(gate,again);
    if (again) IOObjectRelease(again);
    if (!same || !clockProfile(
        fields(gate,@[@"OrchardNativeRevision",@"OrchardNativeState",@"OrchardClassMismatch",
#ifdef ORCHARD_FUSION
                      @"OrchardRadioMapState",@"IOPCIUseDeviceMapper",
#ifdef ORCHARD_STATION_RECEIPT
                      @"OrchardStationReceipt",
#endif
#endif
                      ]),
        fields(pci,@[@"pcidebug",@"orchard,station-mapped",@"orchard,station-clock",
#ifdef ORCHARD_FUSION
                     @"orchard,fusion",
#endif
                     @"orchard,native-wifi-trial",@"orchard,native-wifi-ready",@"orchard,normal-station",
                     @"orchard,station-start",@"orchard,8897-map-trial",@"iommu-selection",
                     @"iommu-parent",@"IOPCIUseDeviceMapper"]),card!=0)) return false;
    if (!card) return serviceAbsent("MarvellW8897Controller");
    return hasParent(card,pci);
}

static io_service_t child(io_service_t card,const char *kind) {
    io_iterator_t it=0;
    if (IORegistryEntryGetChildIterator(card,kIOServicePlane,&it)!=KERN_SUCCESS) return 0;
    io_service_t item=0,chosen=0;
    unsigned count=0;
    while ((item=IOIteratorNext(it))) {
        if (IOObjectConformsTo(item,kind) && ++count==1) chosen=item;
        else IOObjectRelease(item);
    }
    if (chosen && (count!=1 || !IOIteratorIsValid(it))) {
        IOObjectRelease(chosen);
        chosen=0;
    }
    IOObjectRelease(it);
    return chosen;
}

static NSArray *station(io_service_t card) {
    io_service_t again=uniqueService("MarvellW8897Controller");
    io_service_t port=child(card,"OrchardPort"), infra=child(card,"OrchardInfra");
    NSArray *result=nil;
    uint64_t first=0,second=0;
    if (again && IOObjectIsEqualTo(again,card) && hasParent(port,card) && hasParent(infra,card) &&
        IORegistryEntryGetRegistryEntryID(port,&first)==KERN_SUCCESS &&
        IORegistryEntryGetRegistryEntryID(infra,&second)==KERN_SUCCESS && first && second && first!=second) {
        NSDictionary *c=fields(card,@[@"OrchardStationMapper",@"IOPCIUseDeviceMapper",
            @"OrchardNativeController",@"OrchardNativePort",@"OrchardStationStopped",
            @"OrchardNoticeError",@"IOLinkStatus",@"OrchardJoinTotals"]);
        NSDictionary *p=fields(port,@[@"OrchardStationReady",@"BSD Name"]);
        if (clockLink(c,p,fields(infra,@[@"IOInterfaceName"])))
            result=@[@(first),@(second),p[@"BSD Name"],c[@"OrchardJoinTotals"]];
    }
    if (again) IOObjectRelease(again);
    if (port) IOObjectRelease(port);
    if (infra) IOObjectRelease(infra);
    return result;
}

#ifdef ORCHARD_STATION_RECEIPT
static bool status(io_connect_t handle,uint64_t v[5]) {
    uint32_t count=5;
    return IOConnectCallScalarMethod(handle,19,NULL,0,v,&count)==KERN_SUCCESS && receiptResult(v,count);
}
#else
static bool status(io_connect_t handle,uint64_t v[4]) {
    uint32_t count=4;
    return IOConnectCallScalarMethod(handle,19,NULL,0,v,&count)==KERN_SUCCESS && clockResult(v,count);
}
#endif

static int inspect(io_service_t gate,io_service_t pci,io_service_t card,
                   bool attach,bool begin,bool read) {
    if (!ready(gate,pci,card)) {
        puts("Not the exact mapped clock trial with AC, panel and en1. No request.");
        return 77;
    }
    if (!attach && !begin && !read) {
        if (!card) puts("Clock trial waiting for manual attachment. No request.");
        else if (station(card)) puts("Matching station link. No clock request.");
        else { puts("Need a completed station link. No request."); return 77; }
        return 0;
    }
    if (geteuid()!=0 || !isatty(STDIN_FILENO) || !ready(gate,pci,card)) return 77;
    if (attach) {
        if (card) return 77;
        if (IORegistryEntrySetCFProperty(gate,CFSTR("AttachStationV17"),kCFBooleanTrue)!=KERN_SUCCESS)
            return 1;
        puts("Requested matching only. No firmware or clock request. Do not repeat.");
        return 0;
    }
    NSArray *link=card ? station(card) : nil;
    if (!link) return 77;
    io_connect_t handle=0;
    if (IOServiceOpen(card,mach_task_self(),0,&handle)!=KERN_SUCCESS) return 77;
#ifdef ORCHARD_STATION_RECEIPT
    uint64_t v[5]={0};
#else
    uint64_t v[4]={0};
#endif
    bool ok=status(handle,v) && ready(gate,pci,card) && [link isEqual:station(card)];
    if (ok && begin) {
        if (v[0]!=0) {
            puts("Already attempted. Use --status only.");
            ok=false;
        } else {
            ok=IOConnectCallScalarMethod(handle,18,NULL,0,NULL,NULL)==KERN_SUCCESS;
            if (ok) puts("Clock pair requested once. Inspect with --status. Do not repeat.");
            else puts("Clock request not confirmed. Do not retry.");
        }
    }
    if (IOServiceClose(handle)!=KERN_SUCCESS || !ok ||
        !ready(gate,pci,card) || ![link isEqual:station(card)]) return 77;
    if (begin) return 0;
#ifdef ORCHARD_STATION_RECEIPT
    if (v[0]) {
        unsigned bins[7];
        for (unsigned i=0;i<7;++i) bins[i]=(v[4]>>(8*i))&255;
        printf("Station descriptors: other %u, plain %u, base pair %u, partial %u, "
               "unsuitable %u, candidate 32-bit %u, candidate 64-bit %u. No calibrated RX clock.\n",
               bins[0],bins[1],bins[2],bins[3],bins[4],bins[5],bins[6]);
    }
#endif
    if (v[0]!=5) {
        const char *reason[]={"No request.","Pending.","Failed or disconnected.",
                              "Timing budget exceeded.","Clock samples disagree."};
        puts(reason[v[0]]);
        return 77;
    }
    printf("Station clock: %llu and %llu ns request bounds, delta %llu us. "
           "No peer clock, AWDL or AirDrop proof.\n",v[1],v[2],v[3]);
    return 0;
}

int main(int argc,const char **argv) {
    @autoreleasepool {
#ifdef ORCHARD_FUSION
        bool attach=false; // The separate fusion helper owns the two pre-attach checks.
#else
        bool attach=argc==2 && !strcmp(argv[1],"--attach");
#endif
        bool begin=argc==2 && !strcmp(argv[1],"--measure-clock");
        bool read=argc==2 && !strcmp(argv[1],"--status");
        if (argc!=1 && !attach && !begin && !read) return 2;
        io_service_t gate=uniqueService("OrchardNativeGate");
        io_service_t pci=parent(gate),card=uniqueService("MarvellW8897Controller");
        int result=inspect(gate,pci,card,attach,begin,read);
        if (gate) IOObjectRelease(gate);
        if (pci) IOObjectRelease(pci);
        if (card) IOObjectRelease(card);
        return result;
    }
}
