// Inspect a BSD interface without scanning, reading the clipboard or sending any data.
#import <AppKit/AppKit.h>
#import <CoreWLAN/CoreWLAN.h>
#import <SystemConfiguration/SystemConfiguration.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>

// The newer standardShareMenuItem displays an interactive picker; this
// diagnostic only enumerates eligible actions without opening a share UI.
static BOOL hasLocalSend(NSArray *items) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    NSArray *services = [NSSharingService sharingServicesForItems:items];
#pragma clang diagnostic pop
    for (NSSharingService *service in services)
        if ([service.title localizedCaseInsensitiveContainsString:@"LocalSend"] &&
            [service canPerformWithItems:items]) return YES;
    return NO;
}

static BOOL peerLink(void) {
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list)) return NO;
    BOOL found = NO;
    for (const struct ifaddrs *p = list; p; p=p->ifa_next) {
        if (!p->ifa_addr || !p->ifa_name || strcmp(p->ifa_name,"awdl0") ||
            !(p->ifa_flags & IFF_UP) || p->ifa_addr->sa_family != AF_INET6 ||
            p->ifa_addr->sa_len < sizeof(struct sockaddr_in6)) continue;
        const struct sockaddr_in6 *address = (const struct sockaddr_in6 *)p->ifa_addr;
        if (IN6_IS_ADDR_LINKLOCAL(&address->sin6_addr)) { found=YES; break; }
    }
    freeifaddrs(list);
    return found;
}

// A new Wi-Fi hardware port can inherit a saved Ethernet configuration
// from the previous driver. Never infer the service type from its name.
static void describeSavedService(NSString *target) {
    SCPreferencesRef prefs = SCPreferencesCreate(NULL, CFSTR("Orchard Wi-Fi check"), NULL);
    SCNetworkSetRef current = prefs ? SCNetworkSetCopyCurrent(prefs) : NULL;
    NSArray *services = current ? CFBridgingRelease(SCNetworkSetCopyServices(current)) : nil;
    if (current) CFRelease(current);
    unsigned matches = 0;
    BOOL enabled = NO;
    const char *kind = "other";
    for (id item in services) {
        SCNetworkServiceRef service = (__bridge SCNetworkServiceRef)item;
        // SCNetworkServiceGetInterface can substitute the live interface.
        CFStringRef sid = SCNetworkServiceGetServiceID(service);
        if (!sid) continue;
        NSString *path = [NSString stringWithFormat:@"/%@/%@/%@", kSCPrefNetworkServices,
                          sid, kSCEntNetInterface];
        NSDictionary *record = (__bridge NSDictionary *)SCPreferencesPathGetValue(
            prefs, (__bridge CFStringRef)path);
        if (![record isKindOfClass:NSDictionary.class] ||
            ![target isEqual:record[(__bridge NSString *)kSCPropNetInterfaceDeviceName]])
            continue;
        matches++;
        enabled = SCNetworkServiceGetEnabled(service);
        id type = record[(__bridge NSString *)kSCPropNetInterfaceType];
        if ([type isEqual:(__bridge NSString *)kSCNetworkInterfaceTypeIEEE80211]) kind = "IEEE80211";
        else if ([type isEqual:(__bridge NSString *)kSCNetworkInterfaceTypeEthernet]) kind = "Ethernet";
    }
    if (prefs) CFRelease(prefs);
    if (matches == 1) printf("Saved service: %s (%s)\n", kind, enabled ? "enabled" : "disabled");
    else printf("Saved service: %s\n", !services ? "unavailable" : matches ? "ambiguous" : "none");
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        BOOL link = argc == 3 && !strcmp(argv[2], "--link");
        BOOL stationOnly = link || (argc == 3 && !strcmp(argv[2], "--station-only"));
        if (!stationOnly && argc != 2) return 2;
        unsigned index = if_nametoindex(argv[1]);
        if (!index) return 2;
        NSString *target = [NSString stringWithUTF8String:argv[1]];
        NSArray *all = CFBridgingRelease(SCNetworkInterfaceCopyAll());
        NSString *type = nil;
        unsigned matches = 0;
        for (id object in all) {
            SCNetworkInterfaceRef iface = (__bridge SCNetworkInterfaceRef)object;
            if ([target isEqualToString:(__bridge NSString *)SCNetworkInterfaceGetBSDName(iface)]) {
                ++matches;
                type = (__bridge NSString *)SCNetworkInterfaceGetInterfaceType(iface);
            }
        }
        CWWiFiClient *client = [CWWiFiClient sharedWiFiClient];
        NSArray *names = [client interfaceNames];
        BOOL wifi = matches == 1 && [type isEqualToString:(__bridge NSString *)kSCNetworkInterfaceTypeIEEE80211];
        BOOL unique = [[[NSCountedSet alloc] initWithArray:names ?: @[]] countForObject:target] == 1;
        CWInterface *station = unique ? [client interfaceWithName:target] : nil;
        BOOL registered = [station.interfaceName isEqualToString:target];
        BOOL powered = registered && [station powerOn];
        BOOL active = registered && [station serviceActive];
        printf("SystemConfiguration type: %s\n", matches > 1 ? "ambiguous" :
               type ? type.UTF8String : "not published");
        describeSavedService(target);
        printf("Marvell BSD interface in CoreWLAN: %s\n",
               !names ? "interface list unavailable" : registered ? "yes" : "no");
        if (registered)
            printf("CoreWLAN radio power: %s; network service: %s\n",
                   powered ? "on" : "not confirmed", active ? "active" : "not confirmed");
        if (link) {
            if (!wifi || !powered || !active || ![names isEqual:@[target]]) return 77;
            CWChannel *channel = station.wlanChannel;
            BOOL clientMode = station.interfaceMode == kCWInterfaceModeStation;
            BOOL low = channel.channelBand == kCWChannelBand2GHz &&
                       channel.channelNumber >= 1 && channel.channelNumber <= 14;
            BOOL high = channel.channelBand == kCWChannelBand5GHz &&
                        channel.channelNumber >= 36 && channel.channelNumber <= 165;
            printf("CoreWLAN station mode: %s; current channel: %s\n",
                   clientMode ? "yes" : "not confirmed",
                   low ? "2.4 GHz" : high ? "5 GHz" : "not confirmed");
            return clientMode && (low || high) && if_nametoindex(argv[1]) == index &&
                   [client.interfaceNames isEqual:names] && station.serviceActive &&
                   station.powerOn ? 0 : 77;
        }
        if (stationOnly) return wifi && powered && active ? 0 : 77;
        BOOL peer = peerLink();
        NSSharingService *share = [NSSharingService sharingServiceNamed:NSSharingServiceNameSendViaAirDrop];
        // Only test item eligibility for a stock OS file. Never perform the service.
        NSURL *item = [NSURL fileURLWithPath:@"/System/Library/CoreServices/SystemVersion.plist"];
        BOOL offered = [share canPerformWithItems:@[item]];
        BOOL localFile = hasLocalSend(@[item]), localText = hasLocalSend(@[@"Orchard"]);
        printf("System awdl0: %s\n", peer ? "up with link-local IPv6" :
               if_nametoindex("awdl0") ? "present, no active link-local IPv6" : "absent");
        printf("AppKit AirDrop action: %s\n", !share ? "not offered" :
               offered ? "offered for a file" : "present but not offered for a file");
        printf("LocalSend Share action (LAN alternative): file %s, text %s\n",
               localFile ? "offered" : "not seen", localText ? "offered" : "not seen");
        puts("Local capabilities only. No peer discovery, transfer or clipboard test.");
        return wifi && powered && peer && offered ? 0 : 77;
    }
    return 0;
}
