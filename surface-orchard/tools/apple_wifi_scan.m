// One explicit CoreWLAN scan or a passive cache check. Never print network identities.
#import <CoreWLAN/CoreWLAN.h>
#import <Foundation/Foundation.h>
#include <net/if.h>
#include <readpassphrase.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// Distinct probe outcomes for the wrapper. No value encodes an identity.
enum { NoRecords=78, NamesUnavailable=79, NoMatch=80, NoSupportedBand=81 };

// The delegate is weak. Keep it alive through unregistration, and never
// issue synchronous CoreWLAN requests on a notification delivery queue.
@interface CacheObserver : NSObject <CWEventDelegate>
@property(nonatomic,copy) NSString *port;
@property(atomic,readonly) unsigned updates;
@property(atomic) BOOL interrupted;
@end

@implementation CacheObserver
- (void)scanCacheUpdatedForWiFiInterfaceWithName:(NSString *)name {
    if ([name isEqualToString:self.port]) {
        @synchronized (self) { ++_updates; }
    }
}
- (void)clientConnectionInterrupted { self.interrupted=YES; }
- (void)clientConnectionInvalidated { self.interrupted=YES; }
@end

static void cacheCount(CWInterface *port,const char *when) {
    NSSet<CWNetwork *> *cache=port.cachedScanResults;
    if (!cache) {
        printf("CoreWLAN cache %s: unavailable\n",when);
        return;
    }
    unsigned visible=0;
    for (CWNetwork *site in cache) visible+=site.ssidData.length!=0;
    printf("CoreWLAN cache %s: %lu BSS records; names available: %u\n",
           when,(unsigned long)cache.count,visible);
}

static BOOL watchCache(CWWiFiClient *client,CWInterface *port) {
    CacheObserver *listener=[CacheObserver new];
    listener.port=port.interfaceName;
    if (client.delegate || !listener.port.length) return NO;
    client.delegate=listener;
    NSError *error=nil;
    CWEventType type=CWEventTypeScanCacheUpdated;
    if (![client startMonitoringEventWithType:type error:&error]) {
        client.delegate=nil;
        printf("CoreWLAN cache notifications unavailable; error code: %ld\n",(long)error.code);
        return NO;
    }
    cacheCount(port,"before");
    puts("Watching Apple cache notifications for 10 seconds. No scan requested.");
    fflush(stdout);
    NSTimeInterval start=NSProcessInfo.processInfo.systemUptime;
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:10]];
    NSTimeInterval elapsed=NSProcessInfo.processInfo.systemUptime-start;
    BOOL stopped=[client stopMonitoringEventWithType:type error:&error];
    client.delegate=nil;
    if (!stopped || listener.interrupted || elapsed<9.9 || elapsed>12) {
        puts("CoreWLAN observation interrupted. No conclusion.");
        return NO;
    }
    @synchronized (listener) {
        printf("Apple cache notifications for this interface: %u (not a network count)\n",listener.updates);
    }
    return YES;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (geteuid()==0 || argc!=3) return 2;
        BOOL directed=!strcmp(argv[2],"--target");
        BOOL watching=!strcmp(argv[2],"--watch");
        if (!directed && !watching && strcmp(argv[2],"--scan") && strcmp(argv[2],"--cached")) return 2;
        unsigned index=if_nametoindex(argv[1]);
        NSString *target=[NSString stringWithUTF8String:argv[1]];
        CWWiFiClient *client=[CWWiFiClient sharedWiFiClient];
        if (!index || !target || ![client.interfaceNames isEqual:@[target]]) return 77;
        CWInterface *port=[client interfaceWithName:target];
        if (![port.interfaceName isEqual:target] || !port.serviceActive || !port.powerOn) return 77;
        if (watching && !watchCache(client,port)) return 77;
        BOOL active=directed || !strcmp(argv[2],"--scan");
        NSData *filter=nil;
        if (directed) {
            char name[34]={0};
            if (readpassphrase("Network name (not echoed): ",name,sizeof(name),RPP_REQUIRE_TTY) &&
                name[0] && strlen(name)<=32) filter=[NSData dataWithBytes:name length:strlen(name)];
            memset_s(name,sizeof(name),0,sizeof(name));
            if (!filter) return 2;
        }
        NSError *error=nil;
        if (active) cacheCount(port,"before");
        NSSet<CWNetwork *> *sites=active ? [port scanForNetworksWithSSID:filter includeHidden:NO error:&error]
                                         : port.cachedScanResults;
        if (active) cacheCount(port,"after");
        if (error || !sites) {
            printf("CoreWLAN %s unavailable; error code: %ld\n",active?"scan":"cache",(long)error.code);
            return 77;
        }
        unsigned low=0,high=0,visible=0,wpa2=0,matches=0,usable=0;
        for (CWNetwork *site in sites) {
            NSData *name=site.ssidData;
            visible+=name.length!=0;
            if (filter && ![filter isEqual:name]) continue;
            matches++;
            CWChannelBand band=site.wlanChannel.channelBand;
            low+=band==kCWChannelBand2GHz;
            high+=band==kCWChannelBand5GHz;
            usable+=name.length && (band==kCWChannelBand2GHz || band==kCWChannelBand5GHz);
            wpa2+=[site supportsSecurity:kCWSecurityWPA2Personal];
        }
        if (if_nametoindex(argv[1])!=index || ![client.interfaceNames isEqual:@[target]] ||
            !port.serviceActive || !port.powerOn) return 77;
        printf("CoreWLAN %s: %lu BSS records; names available: %u; matching: %u; 2.4 GHz: %u; 5 GHz: %u; WPA2-Personal: %u\n",
               directed?"directed scan":active?"scan":"cache",(unsigned long)sites.count,visible,matches,low,high,wpa2);
        if (!sites.count) return NoRecords;
        if (!visible) return NamesUnavailable;
        if (!matches) return NoMatch;
        return usable ? 0 : NoSupportedBand;
    }
}
