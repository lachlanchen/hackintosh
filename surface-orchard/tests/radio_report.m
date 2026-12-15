// SPDX-License-Identifier: MIT
#include "../radio/mapper/RadioReport.h"
#include <assert.h>

int main(void) {
    @autoreleasepool {
        const uint32_t one=1,zero=0;
        NSData *marker=[NSData dataWithBytes:&one length:1];
        NSData *word=[NSData dataWithBytes:&one length:4];
        NSDictionary *idle=@{@"OrchardRadioMapPolicy":@"host-only-v1",
                             @"OrchardRadioMapState":@"waiting-for-local-request",
                             @"IOPCIUseDeviceMapper":@YES};
        NSDictionary *controller=@{@"pcidebug":@"1:0:0",@"orchard,8897-map-trial":marker,
                                    @"iommu-selection":[NSData dataWithBytes:&zero length:4]};
        NSMutableDictionary *driver=[idle mutableCopy],*pci=[controller mutableCopy];
        assert(radioReport(driver,pci)==RadioWaiting);
        for (NSString *key in idle) {
            [driver removeObjectForKey:key];
            assert(radioReport(driver,pci)==RadioStop);
            driver[key]=idle[key];
        }
        for (NSString *key in controller) {
            pci[key]=word;
            assert(radioReport(driver,pci)==RadioStop);
            pci[key]=controller[key];
        }
        driver[@"IOPCIUseDeviceMapper"]=@1;
        assert(radioReport(driver,pci)==RadioStop);
        driver[@"IOPCIUseDeviceMapper"]=@YES;
        pci[@"iommu-parent"]=@0;
        assert(radioReport(driver,pci)==RadioStop);
        [pci removeObjectForKey:@"iommu-parent"];
        pci[@"IOPCIUseDeviceMapper"]=@NO;
        assert(radioReport(driver,pci)==RadioStop);
        [pci removeObjectForKey:@"iommu-selection"];
        driver[@"OrchardRadioMapState"]=@"host-span-checked-and-released";
        assert(radioReport(driver,pci)==RadioStop);
        [pci removeObjectForKey:@"IOPCIUseDeviceMapper"];
        assert(radioReport(driver,pci)==RadioReleased);
        for (id state in @[@"checking",@"close-not-confirmed",@"release-not-confirmed",@YES]) {
            driver[@"OrchardRadioMapState"]=state;
            assert(radioReport(driver,pci)==RadioStop);
        }
        puts("Radio report: waiting and released, 14 partial or conflicting observations refused.");
    }
    return 0;
}
