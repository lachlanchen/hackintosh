// SPDX-License-Identifier: MIT
#pragma once
#import <Foundation/Foundation.h>

typedef enum { RadioStop, RadioWaiting, RadioReleased } RadioReport;

static RadioReport radioReport(NSDictionary *driver,NSDictionary *pci) {
    const uint8_t one=1;
    const uint32_t zero=0;
    if (![driver isKindOfClass:NSDictionary.class] || ![pci isKindOfClass:NSDictionary.class] ||
        ![driver[@"OrchardRadioMapPolicy"] isEqual:@"host-only-v1"] ||
        driver[@"IOPCIUseDeviceMapper"]!=(__bridge id)kCFBooleanTrue ||
        ![pci[@"pcidebug"] isEqual:@"1:0:0"] ||
        ![pci[@"orchard,8897-map-trial"] isEqual:[NSData dataWithBytes:&one length:1]])
        return RadioStop;
    id state=driver[@"OrchardRadioMapState"];
    if ([state isEqual:@"waiting-for-local-request"] &&
        [pci[@"iommu-selection"] isEqual:[NSData dataWithBytes:&zero length:4]] &&
        !pci[@"iommu-parent"] && !pci[@"IOPCIUseDeviceMapper"]) return RadioWaiting;
    // The PCI framework can remove selection on close. Do not use
    // the state of that hint as proof of mapping or DMA.
    if ([state isEqual:@"host-span-checked-and-released"] && !pci[@"IOPCIUseDeviceMapper"])
        return RadioReleased;
    return RadioStop;
}
