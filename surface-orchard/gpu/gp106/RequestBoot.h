#pragma once
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOKit/ps/IOPowerSources.h>
#import <IOKit/ps/IOPSKeys.h>
#include <CommonCrypto/CommonDigest.h>
#include <sys/sysctl.h>
#include <unistd.h>

static io_service_t uniqueService(const char *name) {
    io_iterator_t iterator=IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching(name),&iterator)!=KERN_SUCCESS)
        return IO_OBJECT_NULL;
    io_service_t first=IOIteratorNext(iterator), extra=IOIteratorNext(iterator);
    bool unique=first && !extra && IOIteratorIsValid(iterator);
    IOObjectRelease(iterator);
    if (extra) IOObjectRelease(extra);
    if (first && !unique) IOObjectRelease(first);
    return unique ? first : IO_OBJECT_NULL;
}

static id property(io_service_t service,CFStringRef key) {
    return CFBridgingRelease(IORegistryEntryCreateCFProperty(service,key,NULL,0));
}

static bool recordedTable(void) {
    io_service_t platform=uniqueService("AppleACPIPlatformExpert");
    if (!platform) return false;
    NSDictionary *tables=property(platform,CFSTR("ACPI Tables"));
    IOObjectRelease(platform);
    if (![tables isKindOfClass:NSDictionary.class]) return false;
    // Includes both remapping units and the 40 MiB Intel display reservation.
    static const unsigned char expected[CC_SHA256_DIGEST_LENGTH]={
        0xaa,0xf9,0x0e,0x0f,0x45,0x3d,0xad,0x21,0xda,0xc6,0x1a,0x53,0x65,0x08,0x19,0x86,
        0x8f,0x65,0xbd,0x3b,0x91,0xc8,0x8f,0x48,0xf1,0x31,0x6e,0x46,0x71,0x61,0x49,0x8d
    };
    unsigned count=0;
    for (NSData *data in tables.allValues) {
        if (![data isKindOfClass:NSData.class] || data.length<4 || memcmp(data.bytes,"DMAR",4)) continue;
        unsigned char digest[CC_SHA256_DIGEST_LENGTH];
        if (++count!=1 || data.length!=136 || !CC_SHA256(data.bytes,136,digest) ||
            memcmp(expected,digest,sizeof(expected))) return false;
    }
    return count==1;
}

static bool allowedBoot(void) {
    char version[32]={0}, args[2048]={0};
    size_t size=sizeof(version);
    if (sysctlbyname("kern.osversion",version,&size,NULL,0) ||
        size!=sizeof("24G720") || memcmp(version,"24G720",sizeof("24G720"))) return false;
    size=sizeof(args);
    if (sysctlbyname("kern.bootargs",args,&size,NULL,0) || !size || size>sizeof(args) ||
        args[size-1]!=0 || strlen(args)!=size-1 || strstr(args,"dart=")) return false;
    CFTypeRef info=IOPSCopyPowerSourcesInfo();
    if (!info) return false;
    CFStringRef power=IOPSGetProvidingPowerSourceType(info);
    bool ac=power && CFEqual(power,CFSTR(kIOPSACPowerValue));
    CFRelease(info);
    if (!ac) return false;
    io_service_t mapper=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("IOMapper"));
    if (!mapper) return false;
    IOObjectRelease(mapper);
    return true;
}
