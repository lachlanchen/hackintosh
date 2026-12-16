// SPDX-License-Identifier: GPL-2.0-only
#import "../radio/clock/StationReport.h"
#include <assert.h>

int main(void) {
    @autoreleasepool {
        NSData *one=[NSData dataWithBytes:"\1" length:1];
        NSMutableDictionary *gate=[@{@"OrchardNativeRevision":@"binding-17",
                                     @"OrchardNativeState":@"waiting"} mutableCopy];
        NSMutableDictionary *pci=[@{@"pcidebug":@"1:0:0",@"orchard,native-wifi-trial":one,
            @"orchard,station-mapped":one,@"orchard,station-clock":one,
            @"iommu-selection":[NSData dataWithBytes:"\0\0\0\0" length:4]} mutableCopy];
        assert(clockProfile(gate,pci,false) && !clockProfile(gate,pci,true));
        for (NSString *field in @[@"orchard,normal-station",@"orchard,station-start",
                                  @"orchard,8897-map-trial",@"iommu-parent",@"IOPCIUseDeviceMapper"]) {
            pci[field]=@NO;
            assert(!clockProfile(gate,pci,false));
            [pci removeObjectForKey:field];
        }
        for (NSDictionary *d in @[gate,pci]) for (NSString *key in d) {
            NSMutableDictionary *bad=d.mutableCopy;
            for (id val in @[@0,@YES,@"binding-16",@"binding-12",NSNull.null]) {
                bad[key]=val;
                assert(!clockProfile(d==gate ? bad : gate,d==pci ? bad : pci,false));
            }
        }
        gate[@"OrchardNativeState"]=@"matching";
        assert(!clockProfile(gate,pci,true));
        pci[@"orchard,native-wifi-ready"]=one;
        assert(clockProfile(gate,pci,true) && !clockProfile(gate,pci,false));
        uint32_t joins[]={2,0,1,1,1,0,1,1,1,15,0};
        NSMutableDictionary *card=[@{@"OrchardStationMapper":@"device-v1",
            @"IOPCIUseDeviceMapper":@YES,@"OrchardNativeController":@YES,
            @"OrchardNativePort":@YES,@"IOLinkStatus":@3,
            @"OrchardJoinTotals":[NSData dataWithBytes:joins length:sizeof(joins)]} mutableCopy];
        NSDictionary *port=@{@"BSD Name":@"en7",@"OrchardStationReady":@YES};
        NSDictionary *infra=@{@"IOInterfaceName":@"en7"};
        assert(clockLink(card,port,infra));
        for (NSDictionary *d in @[card,port,infra]) for (NSString *key in d) {
            NSMutableDictionary *bad=d.mutableCopy;
            [bad removeObjectForKey:key];
            assert(!clockLink(d==card ? bad : card,d==port ? bad : port,d==infra ? bad : infra));
        }
        for (id bad in @[@0,@(-1),@3.0,@1,@NO,@0x100000003ULL]) {
            card[@"IOLinkStatus"]=bad;
            assert(!clockLink(card,port,infra));
        }
        card[@"IOLinkStatus"]=@3;
        for (unsigned i=0;i<11;++i) {
            if (i==1) continue;
            joins[i]^=1;
            card[@"OrchardJoinTotals"]=[NSData dataWithBytes:joins length:sizeof(joins)];
            assert(!clockLink(card,port,infra));
            joins[i]^=1;
        }
        for (uint64_t code=0;code<7;++code) {
            uint64_t values[]={code,0,0,0};
            assert(clockResult(values,4)==(code<5));
            values[1]=values[2]=1000000;
            values[3]=65535;
            assert(clockResult(values,4)==(code==5));
            for (unsigned i=1;i<4;++i) {
                ++values[i];
                assert(!clockResult(values,4));
                --values[i];
            }
            assert(!clockResult(values,3));
        }
#ifdef ORCHARD_STATION_RECEIPT
        const uint64_t tag=0x1900000000000000ULL;
        uint64_t report[5]={0,0,0,0,tag};
        assert(receiptResult(report,5) && !receiptResult(report,4) && !receiptResult(NULL,5));
        report[4]|=1;
        assert(!receiptResult(report,5));
        report[0]=5; report[1]=report[2]=report[3]=1;
        for (unsigned i=0;i<7;++i) {
            for (unsigned n=0;n<256;++n) {
                report[4]=tag|((uint64_t)n<<(i*8));
                assert(receiptResult(report,5)==(n<=128));
            }
        }
        report[4]=tag|0x10101010101020ULL;
        assert(receiptResult(report,5));
        ++report[4];
        assert(!receiptResult(report,5));
        report[4]=tag^(1ULL<<63);
        assert(!receiptResult(report,5));
#endif
        puts("Station clock helper: strict gate, port, association and timing reports. Host only.");
    }
}
