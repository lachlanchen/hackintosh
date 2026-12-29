// Inspect a BSD interface without scanning, reading the clipboard or sending any data.
#import <AppKit/AppKit.h>
#import <CoreWLAN/CoreWLAN.h>
#import <SystemConfiguration/SystemConfiguration.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_media.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/sockio.h>
#include <unistd.h>

// Keep the read-only BSD probe in check_airdrop.py in sync with this SDK.
_Static_assert(sizeof(struct ifreq) == 32 && SIOCGIFFUNCTIONALTYPE == 0xc02069adUL &&
               offsetof(struct ifreq, ifr_ifru.ifru_functional_type) == 16 &&
               IFRTYPE_FUNCTIONAL_WIRED == 2 && IFRTYPE_FUNCTIONAL_WIFI_INFRA == 3 &&
               IFRTYPE_FUNCTIONAL_WIFI_AWDL == 4, "verify functional type ABI");
_Static_assert(sizeof(struct ifmediareq) == 44 && IFNAMSIZ == 16 &&
               offsetof(struct ifmediareq, ifm_current) == 16 &&
               offsetof(struct ifmediareq, ifm_status) == 24 &&
               offsetof(struct ifmediareq, ifm_active) == 28 &&
               offsetof(struct ifmediareq, ifm_count) == 32 &&
               offsetof(struct ifmediareq, ifm_ulist) == 36 &&
               SIOCGIFMEDIA == 0xc02c6938UL, "verify ifmediareq ABI");
_Static_assert(IFM_NMASK == 0xe0 && IFM_IEEE80211 == 0x80 && IFM_ETHER == 0x20 &&
               (IFM_AVALID | IFM_ACTIVE) == 3, "verify IFM masks");

// A CoreWLAN channel is a local observation, not a regulatory grant
// or proof of an Apple peer. Do not use a cached association request.
typedef struct {
    CWChannelBand band;
    NSInteger number;
    CWChannelWidth width;
} StationChannel;

static StationChannel stationChannel(CWInterface *station) {
    if (station && station.interfaceMode == kCWInterfaceModeStation) {
        CWChannel *value = station.wlanChannel;
        if (value) return (StationChannel){value.channelBand, value.channelNumber, value.channelWidth};
    }
    return (StationChannel){0};
}

static BOOL stableChannel(StationChannel a, StationChannel b) {
    return a.number == b.number && a.band == b.band && a.width == b.width &&
        ((a.band == kCWChannelBand2GHz && a.number >= 1 && a.number <= 14) ||
         (a.band == kCWChannelBand5GHz && a.number >= 36 && a.number <= 165));
}

enum { Home6 = 1, Home44 = 2, Home149 = 4, HasList = 8,
#ifdef ORCHARD_NO_PEER_HINT
       PeerHint = 0,
#else
       PeerHint = 1,
#endif
#ifdef ORCHARD_HOME_36
       Home36 = 16,
#else
       Home36 = 0,
#endif
       HomeMask = Home6 | Home36 | Home44 | Home149 };

static unsigned homeBit(StationChannel c) {
    if (c.band == kCWChannelBand2GHz && c.number == 6) return Home6;
    if (c.band == kCWChannelBand5GHz && c.number == 36) return Home36;
    if (c.band == kCWChannelBand5GHz && c.number == 44) return Home44;
    if (c.band == kCWChannelBand5GHz && c.number == 149) return Home149;
    return 0;
}

static unsigned peerBands(CWInterface *station) {
    NSSet<CWChannel *> *list = station.supportedWLANChannels;
    if (!list.count) return 0;
    unsigned mask = HasList;
    for (CWChannel *c in list) {
        if (c.channelWidth == kCWChannelWidth20MHz)
            mask |= homeBit((StationChannel){c.channelBand, c.channelNumber, c.channelWidth});
    }
    return mask;
}

static unsigned cachedHomes(CWInterface *station) {
    NSSet<CWNetwork *> *cache = station.cachedScanResults;
    if (!cache.count) return 0;
    unsigned mask = HasList;
    for (CWNetwork *entry in cache) {
        CWChannel *c = entry.wlanChannel;
        if (c && c.channelWidth == kCWChannelWidth20MHz)
            mask |= homeBit((StationChannel){c.channelBand, c.channelNumber, c.channelWidth});
    }
    return mask;
}

// Reduce each reading to channel bits. A repeated channel is not necessarily
// the same network or an indication that the owner can use it.
static unsigned cachedMatches(unsigned bands, unsigned latest, unsigned first, unsigned last) {
    if (!(bands & HasList) || !(bands & Home6) || bands != latest ||
        !(first & HasList) || first != last) return 0;
    return bands & first & HomeMask;
}

static void printCachedMatches(unsigned matches) {
    if (!matches) {
        puts("Wi-Fi cache: no stable 20 MHz candidate confirmed. No scan requested.");
        return;
    }
    printf("Wi-Fi cache: 20 MHz entries on%s%s%s%s. Not evidence of access or an Apple peer. No scan requested.\n",
           matches & Home6 ? " 6" : "", matches & Home36 ? " 36" : "",
           matches & Home44 ? " 44" : "", matches & Home149 ? " 149" : "");
}

// The 5 GHz experiment also needs 2.4 GHz channel 6. Apple's list is
// not evidence of permission to transmit or to leave the home channel.
static const char *peerIssue(StationChannel c, unsigned before, unsigned after) {
    unsigned bit = homeBit(c);
    if (!bit) return Home36 ? "Outside channels 6, 36, 44 and 149. Wi-Fi can still work." :
                              "Outside channels 6, 44 and 149. Wi-Fi can still work.";
    if (c.width != kCWChannelWidth20MHz) return "20 MHz home width not confirmed.";
    if (!(before & HasList) || before != after) return "Stable Apple channel list not confirmed.";
    if (!(before & Home6)) return "Apple did not list channel 6 at 20 MHz.";
    if (!(before & bit)) return "Apple did not list the 5 GHz home channel at 20 MHz.";
    return NULL;
}

static const char *peerHint(StationChannel c, unsigned before, unsigned after) {
    return peerIssue(c, before, after) ?:
        "Required channels listed by Apple. This does not prove transmit permission, timing or a peer.";
}

static BOOL validPeer(const char *name) {
    if (strncmp(name,"awdl",4) || !name[4] || (name[4]=='0' && name[5])) return NO;
    unsigned long unit = 0;
    for (const char *p = name+4; *p; ++p) {
        if (*p<'0' || *p>'9') return NO;
        unit = unit*10 + (unsigned)(*p-'0');
        if (unit > 0x7fffffffUL) return NO;
    }
    return YES;
}

static BOOL peerLink(const char *name, unsigned index) {
    if (!index || if_nametoindex(name) != index) return NO;
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list)) return NO;
    BOOL found = NO;
    for (const struct ifaddrs *p = list; p; p=p->ifa_next) {
        if (!p->ifa_addr || !p->ifa_name || strcmp(p->ifa_name,name) ||
            !(p->ifa_flags & IFF_UP) || p->ifa_addr->sa_family != AF_INET6 ||
            p->ifa_addr->sa_len < sizeof(struct sockaddr_in6)) continue;
        const struct sockaddr_in6 *address = (const struct sockaddr_in6 *)p->ifa_addr;
        if (IN6_IS_ADDR_LINKLOCAL(&address->sin6_addr)) { found=YES; break; }
    }
    freeifaddrs(list);
    return found && if_nametoindex(name) == index;
}

static const char *field(id value) {
    for (NSString *name in @[@"AirPort", @"Wi-Fi", @"Ethernet", @"IEEE80211"])
        if ([value isEqual:name]) return name.UTF8String;
    return value ? "other" : "absent";
}

static NSDictionary *interfaceRecord(SCPreferencesRef preferences, SCNetworkServiceRef service) {
    CFStringRef sid = SCNetworkServiceGetServiceID(service);
    if (!sid) return nil;
    NSString *path = [NSString stringWithFormat:@"/%@/%@/%@", kSCPrefNetworkServices,
                      sid, kSCEntNetInterface];
    id record = (__bridge id)SCPreferencesPathGetValue(preferences, (__bridge CFStringRef)path);
    return [record isKindOfClass:NSDictionary.class] ? record : nil;
}

// Saved Type is a configuration schema field, not the live hardware class.
static NSDictionary *describeSavedService(NSString *target) {
    SCPreferencesRef prefs = SCPreferencesCreate(NULL, CFSTR("Orchard Wi-Fi check"), NULL);
    SCNetworkSetRef current = prefs ? SCNetworkSetCopyCurrent(prefs) : NULL;
    NSArray *services = current ? CFBridgingRelease(SCNetworkSetCopyServices(current)) : nil;
    if (current) CFRelease(current);
    unsigned matches = 0;
    BOOL enabled = NO;
    NSDictionary *saved = nil;
    for (id item in services) {
        SCNetworkServiceRef service = (__bridge SCNetworkServiceRef)item;
        // SCNetworkServiceGetInterface can substitute the live interface.
        NSDictionary *record = interfaceRecord(prefs,service);
        if (![target isEqual:record[(__bridge NSString *)kSCPropNetInterfaceDeviceName]])
            continue;
        matches++;
        enabled = SCNetworkServiceGetEnabled(service);
        saved = record;
    }
    if (prefs) CFRelease(prefs);
    if (matches != 1) {
        printf("Saved service: %s\n", !services ? "unavailable" : matches ? "ambiguous" : "none");
        return nil;
    }
    printf("Saved service: Type=%s, Hardware=%s (%s)\n", field(saved[@"Type"]),
           field(saved[@"Hardware"]), enabled ? "enabled" : "disabled");
    return enabled ? saved : nil;
}

static BOOL projectService(SCPreferencesRef scratch, NSDictionary *saved, NSDictionary *model,
                           NSString *target) {
    if (![target isEqual:model[@"DeviceName"]] || ![model[@"Type"] isEqual:@"Ethernet"] ||
        ![model[@"Hardware"] isEqual:@"AirPort"] || ![saved[@"Type"] isEqual:model[@"Type"]] ||
        ![@[@"AirPort",@"Ethernet"] containsObject:saved[@"Hardware"]]) return NO;
    SCPreferencesRef live = SCPreferencesCreate(NULL, CFSTR("Orchard service order"), NULL);
    SCNetworkSetRef current = live ? SCNetworkSetCopyCurrent(live) : NULL;
    if (!current) {
        if (live) CFRelease(live);
        return NO;
    }
    NSArray *order = [(__bridge NSArray *)SCNetworkSetGetServiceOrder(current) copy];
    NSArray *services = CFBridgingRelease(SCNetworkSetCopyServices(current));
    NSMutableDictionary *ports = [NSMutableDictionary dictionary];
    NSString *sid = nil;
    unsigned matched = 0;
    for (id object in services) {
        SCNetworkServiceRef service = (__bridge SCNetworkServiceRef)object;
        NSString *key = (__bridge NSString *)SCNetworkServiceGetServiceID(service);
        NSDictionary *row = interfaceRecord(live, service);
        if (!key || !row) continue;
        if ([row[@"DeviceName"] isEqual:target]) {
            ++matched;
            if ([row isEqual:saved] && SCNetworkServiceGetEnabled(service)) sid=key;
        }
        ports[key] = @{@"Interface":row};
    }
    CFRelease(current);
    CFRelease(live);
    if (matched!=1 || !sid || order.count<2 || ![order[1] isEqual:sid] ||
        ![ports[order[0]][@"Interface"][@"DeviceName"] isEqual:@"en1"] ||
        [NSSet setWithArray:order].count!=order.count) return NO;

    // Copy just interface dictionaries and order. Exercise the actual path
    // API on scratch only: no secrets, protocol dictionaries or live writes.
    NSDictionary *baseline = @{@"Ports":[ports copy], @"Order":order};
    NSString *path = [NSString stringWithFormat:@"/Review/Ports/%@/Interface",sid];
    NSMutableDictionary *candidate = [saved mutableCopy];
    candidate[@"Hardware"] = model[@"Hardware"];
    ports[sid] = @{@"Interface":candidate};
    NSDictionary *expected = @{@"Ports":ports, @"Order":order};
    if (!SCPreferencesSetValue(scratch, CFSTR("Review"), (__bridge CFDictionaryRef)baseline) ||
        !SCPreferencesPathSetValue(scratch, (__bridge CFStringRef)path, (__bridge CFDictionaryRef)candidate) ||
        ![expected isEqual:(__bridge id)SCPreferencesGetValue(scratch,CFSTR("Review"))] ||
        !SCPreferencesPathSetValue(scratch, (__bridge CFStringRef)path, (__bridge CFDictionaryRef)saved) ||
        ![baseline isEqual:(__bridge id)SCPreferencesGetValue(scratch,CFSTR("Review"))]) return NO;
    puts("Scratch service and rollback matched. Same IDs and order; independent en1 first.");
    return YES;
}

static BOOL reviewService(SCNetworkInterfaceRef iface, NSDictionary *saved, NSString *target) {
    if (!saved || getuid()==0 || geteuid()==0) return NO;
    // Create an isolated, empty session. No set, persistent write or apply.
    NSString *path = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    SCPreferencesRef scratch = SCPreferencesCreate(NULL, CFSTR("Orchard model"), (__bridge CFStringRef)path);
    if (!scratch) return NO;
    SCNetworkServiceRef model = SCPreferencesGetValue(scratch,kSCPrefNetworkServices) ? NULL :
        SCNetworkServiceCreate(scratch,iface);
    NSDictionary *record = model && SCNetworkServiceEstablishDefaultConfiguration(model) ?
        interfaceRecord(scratch,model) : nil;
    BOOL matched = record && projectService(scratch,saved,record,target);
    if (model) CFRelease(model);
    CFRelease(scratch);
    if (![target isEqual:record[@"DeviceName"]] || !record[@"Type"] || !record[@"Hardware"] ||
        [[NSFileManager defaultManager] fileExistsAtPath:path]) return NO;
    printf("Generated Wi-Fi service: Type=%s, Hardware=%s\n",
           field(record[@"Type"]), field(record[@"Hardware"]));
    printf("Matches saved Type: %s; Hardware: %s. No configuration saved or applied.\n",
           [saved[@"Type"] isEqual:record[@"Type"]] ? "yes" : "no",
           [saved[@"Hardware"] isEqual:record[@"Hardware"]] ? "yes" : "no");
    return matched;
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        BOOL requireHome = argc == 3 && !strcmp(argv[2], "--peer-link");
        if (requireHome && !PeerHint) return 77;
        BOOL link = requireHome || (argc == 3 && !strcmp(argv[2], "--link"));
        BOOL review = argc == 3 && !strcmp(argv[2], "--review-service");
        BOOL stationOnly = link || review || (argc == 3 && !strcmp(argv[2], "--station-only"));
        const char *peerName = argc == 4 && !strcmp(argv[2],"--awdl") ? argv[3] : NULL;
        if (peerName ? !validPeer(peerName) : (!stationOnly && argc != 2)) return 2;
        unsigned index = if_nametoindex(argv[1]);
        if (!index) return 2;
        unsigned peerIndex = peerName ? if_nametoindex(peerName) : 0;
        if (peerIndex == index) return 2;
        NSString *target = [NSString stringWithUTF8String:argv[1]];
        NSArray *all = CFBridgingRelease(SCNetworkInterfaceCopyAll());
        NSString *type = nil;
        id selected = nil;
        unsigned matches = 0;
        for (id object in all) {
            SCNetworkInterfaceRef iface = (__bridge SCNetworkInterfaceRef)object;
            if ([target isEqualToString:(__bridge NSString *)SCNetworkInterfaceGetBSDName(iface)]) {
                ++matches;
                selected = object;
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
        BOOL inspectHome = (link || !stationOnly) && wifi && powered && active && [names isEqual:@[target]];
        StationChannel initial = inspectHome ? stationChannel(station) : (StationChannel){0};
        BOOL inspectPeer = PeerHint && inspectHome;
        BOOL alternatives = link && !requireHome && inspectPeer && stableChannel(initial, initial) && !homeBit(initial);
        unsigned bands = inspectPeer && (homeBit(initial) || alternatives) ? peerBands(station) : 0;
        unsigned cache = alternatives ? cachedHomes(station) : 0;
        printf("SystemConfiguration type: %s\n", matches > 1 ? "ambiguous" :
               type ? type.UTF8String : "not published");
        NSDictionary *saved = describeSavedService(target);
        if (review && (!wifi || !powered || !active || ![names isEqual:@[target]] ||
                       !reviewService((__bridge SCNetworkInterfaceRef)selected,saved,target) ||
                       if_nametoindex(argv[1]) != index))
            return 77;
        printf("Marvell BSD interface in CoreWLAN: %s\n",
               !names ? "interface list unavailable" : registered ? "yes" : "no");
        if (registered)
            printf("CoreWLAN radio power: %s; network service: %s\n",
                   powered ? "on" : "not confirmed", active ? "active" : "not confirmed");
        if (link) {
            unsigned last = alternatives ? cachedHomes(station) : 0;
            unsigned latest = inspectPeer && (homeBit(initial) || alternatives) ? peerBands(station) : 0;
            if (!inspectHome || if_nametoindex(argv[1]) != index ||
                ![client.interfaceNames isEqual:names] || !station.serviceActive || !station.powerOn ||
                !stableChannel(initial, stationChannel(station))) {
                puts("CoreWLAN station mode and stable channel not confirmed.");
                return 77;
            }
            printf("CoreWLAN station mode: yes; current channel: %ld (%s)\n",
                   (long)initial.number, initial.band == kCWChannelBand2GHz ? "2.4 GHz" : "5 GHz");
            if (inspectPeer) printf("Same-channel peer experiment: %s\n", peerHint(initial, bands, latest));
            if (requireHome && peerIssue(initial, bands, latest)) return 77;
            if (alternatives) printCachedMatches(cachedMatches(bands, latest, cache, last));
            return 0;
        }
        if (stationOnly) return wifi && powered && active ? 0 : 77;
        BOOL peer = peerLink(peerName,peerIndex);
        NSSharingService *share = [NSSharingService sharingServiceNamed:NSSharingServiceNameSendViaAirDrop];
        // Only test item eligibility for a stock OS file. Never perform the service.
        NSURL *item = [NSURL fileURLWithPath:@"/System/Library/CoreServices/SystemVersion.plist"];
        BOOL offered = [share canPerformWithItems:@[item]];
        peer = peer && peerLink(peerName,peerIndex);
        unsigned latest = inspectPeer && homeBit(initial) ? peerBands(station) : 0;
        if (inspectPeer && if_nametoindex(argv[1]) == index && [client.interfaceNames isEqual:names] &&
            station.serviceActive && station.powerOn && stableChannel(initial, stationChannel(station)))
            printf("Same-channel peer experiment: %s\n", peerHint(initial, bands, latest));
        if (peerName)
            printf("Marvell %s: %s\n", peerName, peer ? "up with link-local IPv6" :
                   peerIndex ? "no stable link-local IPv6" : "absent");
        else
            puts("No verified Marvell AWDL interface.");
        printf("AppKit AirDrop action: %s\n", !share ? "not offered" :
               offered ? "offered for a file" : "present but not offered for a file");
        puts("Local capabilities only. No peer discovery, transfer or clipboard test.");
        return wifi && active && powered && peer && offered && if_nametoindex(argv[1]) == index &&
               [client.interfaceNames isEqual:names] && station.serviceActive && station.powerOn ? 0 : 77;
    }
    return 0;
}
