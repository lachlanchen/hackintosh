// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#import <Foundation/Foundation.h>

static bool clockProfile(NSDictionary *gate,NSDictionary *pci,bool attached) {
    const uint8_t one=1;
    NSData *mark=[NSData dataWithBytes:&one length:1];
    if (![gate isKindOfClass:NSDictionary.class] || ![pci isKindOfClass:NSDictionary.class] ||
#ifdef ORCHARD_FUSION
#ifdef ORCHARD_STATION_RECEIPT
        ![gate[@"OrchardStationReceipt"] isEqual:@"rx-v1"] ||
#endif
        !attached || ![gate[@"OrchardNativeRevision"] isEqual:@"binding-18"] ||
        ![gate[@"OrchardRadioMapState"] isEqual:@"host-span-checked-and-released"] ||
        gate[@"IOPCIUseDeviceMapper"]!=(__bridge id)kCFBooleanTrue ||
        ![pci[@"orchard,fusion"] isEqual:mark] || gate[@"OrchardClassMismatch"] ||
#else
        ![gate[@"OrchardNativeRevision"] isEqual:@"binding-17"] || gate[@"OrchardClassMismatch"] ||
#endif
        ![pci[@"pcidebug"] isEqual:@"1:0:0"] || ![pci[@"orchard,native-wifi-trial"] isEqual:mark] ||
        ![pci[@"orchard,station-mapped"] isEqual:mark] || ![pci[@"orchard,station-clock"] isEqual:mark] ||
        pci[@"orchard,station-start"] || pci[@"orchard,normal-station"] || pci[@"orchard,8897-map-trial"])
        return false;
    if (attached) return [gate[@"OrchardNativeState"] isEqual:@"matching"] &&
        [pci[@"orchard,native-wifi-ready"] isEqual:mark];
    const uint32_t zero=0;
    return [gate[@"OrchardNativeState"] isEqual:@"waiting"] && !pci[@"orchard,native-wifi-ready"] &&
        [pci[@"iommu-selection"] isEqual:[NSData dataWithBytes:&zero length:4]] &&
        !pci[@"iommu-parent"] && !pci[@"IOPCIUseDeviceMapper"];
}

// Require a live published interface and a single completed join, with
// no rejected address changes. Never request SSIDs or credentials.
static bool clockLink(NSDictionary *card,NSDictionary *port,NSDictionary *infra) {
    id enabled=(__bridge id)kCFBooleanTrue;
    if (![card isKindOfClass:NSDictionary.class] || ![port isKindOfClass:NSDictionary.class] ||
        ![infra isKindOfClass:NSDictionary.class] ||
        ![card[@"OrchardStationMapper"] isEqual:@"device-v1"] || card[@"IOPCIUseDeviceMapper"]!=enabled ||
        card[@"OrchardNativeController"]!=enabled || card[@"OrchardNativePort"]!=enabled ||
        card[@"OrchardStationStopped"] || card[@"OrchardNoticeError"] ||
        port[@"OrchardStationReady"]!=enabled) return false;
    NSString *name=port[@"BSD Name"];
    NSNumber *status=card[@"IOLinkStatus"];
    NSData *data=card[@"OrchardJoinTotals"];
    uint32_t joins[11];
    if (![name isKindOfClass:NSString.class] || ![name hasPrefix:@"en"] ||
        name.length<3 || name.length>5 || [name isEqual:@"en1"] ||
        ![name isEqual:infra[@"IOInterfaceName"]] || ![status isKindOfClass:NSNumber.class] ||
        CFGetTypeID((__bridge CFTypeRef)status)!=CFNumberGetTypeID() ||
        CFNumberIsFloatType((__bridge CFNumberRef)status) ||
        status.unsignedLongLongValue>UINT32_MAX || (status.unsignedIntValue&3)!=3 ||
        ![data isKindOfClass:NSData.class] || data.length!=sizeof(joins)) return false;
    for (NSUInteger i=2;i<name.length;++i)
        if ([name characterAtIndex:i]<'0' || [name characterAtIndex:i]>'9') return false;
    [data getBytes:joins length:sizeof(joins)];
    return joins[0]==2 && joins[2]>=joins[3] && joins[3]==joins[4] && !joins[5] &&
        joins[6]>=1 && joins[7]==1 && joins[8]==1 && joins[9]==15 && !joins[10];
}

static bool clockResult(const uint64_t values[4],uint32_t count) {
    if (count!=4 || !values || values[0]>5) return false;
    if (values[0]!=5) return !values[1] && !values[2] && !values[3];
    return values[1] && values[1]<=1000000 && values[2] && values[2]<=1000000 &&
        values[3] && values[3]<=65535;
}

#ifdef ORCHARD_STATION_RECEIPT
static bool receiptResult(const uint64_t *values,uint32_t count) {
    if (count!=5 || !clockResult(values,4) || (values[4]>>56)!=0x19) return false;
    unsigned total=0;
    for (unsigned i=0;i<7;++i) total+=(values[4]>>(8*i))&255;
    return total<=128 && (values[0] || !total);
}
#endif
