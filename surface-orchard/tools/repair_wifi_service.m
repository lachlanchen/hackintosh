// Correct only the hardware type left by the older Surface Ethernet shim.
// No service removal, power action, credential access or interface rename.
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <SystemConfiguration/SystemConfiguration.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

static const char *receipt = "/var/db/art.lazying.orchard-marvell-service-v1.plist";

static id property(io_object_t object, CFStringRef key) {
    return CFBridgingRelease(IORegistryEntryCreateCFProperty(object,key,kCFAllocatorDefault,0));
}

static BOOL idleStatus(id status) {
    return [status isKindOfClass:NSNumber.class] &&
        CFGetTypeID((__bridge CFTypeRef)status)==CFNumberGetTypeID() && [status isEqual:@1];
}

static BOOL unaddressed(void) {
    struct ifaddrs *all=NULL;
    if (getifaddrs(&all)) return NO;
    BOOL idle=YES;
    for (struct ifaddrs *p=all;p;p=p->ifa_next) {
        if (!p->ifa_addr || !p->ifa_name || strcmp(p->ifa_name,"en5")) continue;
        if (p->ifa_addr->sa_family==AF_INET ||
            (p->ifa_addr->sa_family==AF_INET6 &&
             !IN6_IS_ADDR_LINKLOCAL(&((struct sockaddr_in6 *)p->ifa_addr)->sin6_addr))) {
            idle=NO;
            break;
        }
    }
    freeifaddrs(all);
    return idle;
}

// Pin the live interface and its controller. Never infer a radio from an en unit.
static NSArray *station(void) {
    char build[32]={};
    size_t len=sizeof(build);
    if (sysctlbyname("kern.osversion",build,&len,NULL,0) || strcmp(build,"24G720")) return nil;
    NSDictionary *ipv4=CFBridgingRelease(SCDynamicStoreCopyValue(NULL,CFSTR("State:/Network/Global/IPv4")));
    if (![ipv4[@"PrimaryInterface"] isEqual:@"en1"] || !if_nametoindex("en1") || !unaddressed()) return nil;
    io_iterator_t cards=0, children=0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("MarvellW8897Controller"),&cards))
        return nil;
    io_service_t card=IOIteratorNext(cards), extra=IOIteratorNext(cards);
    uint64_t owner=0, port=0, infra=0;
    BOOL ok=card && !extra && IOIteratorIsValid(cards) &&
        IORegistryEntryGetRegistryEntryID(card,&owner)==KERN_SUCCESS &&
        [property(card,CFSTR("CFBundleIdentifier")) isEqual:@"brainworks.driver.MarvellW8897"] &&
        [property(card,CFSTR("IOPCIPrimaryMatch")) isEqual:@"0x2b3811ab"] &&
        property(card,CFSTR("OrchardNativeController"))==(__bridge id)kCFBooleanTrue &&
        property(card,CFSTR("OrchardNativePort"))==(__bridge id)kCFBooleanTrue &&
        !property(card,CFSTR("OrchardStationStopped")) && !property(card,CFSTR("OrchardNoticeError")) &&
        idleStatus(property(card,CFSTR("IOLinkStatus"))) &&
        IORegistryEntryGetChildIterator(card,kIOServicePlane,&children)==KERN_SUCCESS;
    while (ok) {
        io_object_t c=IOIteratorNext(children);
        if (!c) break;
        if (IOObjectConformsTo(c,"OrchardPort"))
            ok=!port && IORegistryEntryGetRegistryEntryID(c,&port)==KERN_SUCCESS &&
                [property(c,CFSTR("BSD Name")) isEqual:@"en5"] &&
                property(c,CFSTR("OrchardStationReady"))==(__bridge id)kCFBooleanTrue;
        if (ok && IOObjectConformsTo(c,"OrchardInfra"))
            ok=!infra && IORegistryEntryGetRegistryEntryID(c,&infra)==KERN_SUCCESS &&
                [property(c,CFSTR("IOInterfaceName")) isEqual:@"en5"];
        IOObjectRelease(c);
    }
    ok=ok && owner && port && infra && IOIteratorIsValid(children) && IOIteratorIsValid(cards);
    if (children) IOObjectRelease(children);
    if (card) IOObjectRelease(card);
    if (extra) IOObjectRelease(extra);
    IOObjectRelease(cards);
    unsigned index=if_nametoindex("en5");
    return ok && index ? @[@(owner),@(port),@(infra),@(index)] : nil;
}

static NSDictionary *snapshot(SCPreferencesRef prefs) {
    SCNetworkSetRef set=SCNetworkSetCopyCurrent(prefs);
    if (!set) return nil;
    NSArray *order=[(__bridge NSArray *)SCNetworkSetGetServiceOrder(set) copy];
    NSArray *services=CFBridgingRelease(SCNetworkSetCopyServices(set));
    CFRelease(set);
    if (order.count<2 || [NSSet setWithArray:order].count!=order.count) return nil;
    NSDictionary *saved=nil;
    unsigned first=0, second=0;
    for (id item in services) {
        SCNetworkServiceRef svc=(__bridge SCNetworkServiceRef)item;
        NSString *sid=(__bridge NSString *)SCNetworkServiceGetServiceID(svc);
        if (!sid || ![[NSUUID alloc] initWithUUIDString:sid]) return nil;
        NSString *path=[NSString stringWithFormat:@"/NetworkServices/%@/Interface",sid];
        NSDictionary *record=(__bridge NSDictionary *)SCPreferencesPathGetValue(prefs,(__bridge CFStringRef)path);
        if (![record isKindOfClass:NSDictionary.class]) return nil;
        if ([record[@"DeviceName"] isEqual:@"en1"]) {
            if (++first!=1 || ![order[0] isEqual:sid] || !SCNetworkServiceGetEnabled(svc)) return nil;
        }
        if (![record[@"DeviceName"] isEqual:@"en5"]) continue;
        if (++second!=1 || ![order[1] isEqual:sid] || !SCNetworkServiceGetEnabled(svc) ||
            record.count!=4 || ![record[@"UserDefinedName"] isKindOfClass:NSString.class] ||
            ![record[@"Type"] isEqual:@"Ethernet"] ||
            ![@[@"AirPort",@"Ethernet"] containsObject:record[@"Hardware"]]) return nil;
        saved=@{@"Order":order,@"Interface":[record copy],@"Path":path};
    }
    return first==1 && second==1 ? saved : nil;
}

static NSDictionary *candidate(NSDictionary *saved) {
    if (![saved isKindOfClass:NSDictionary.class] || saved.count!=3 ||
        ![saved[@"Interface"] isKindOfClass:NSDictionary.class] ||
        ![saved[@"Order"] isKindOfClass:NSArray.class] || [saved[@"Order"] count]<2 ||
        ![saved[@"Path"] isKindOfClass:NSString.class]) return nil;
    NSString *service=saved[@"Order"][1];
    if (![service isKindOfClass:NSString.class] || ![[NSUUID alloc] initWithUUIDString:service] ||
        ![saved[@"Path"] isEqual:[NSString stringWithFormat:@"/NetworkServices/%@/Interface",service]]) return nil;
    NSMutableDictionary *row=[saved[@"Interface"] mutableCopy];
    if (row.count!=4 || ![row[@"DeviceName"] isEqual:@"en5"] ||
        ![row[@"UserDefinedName"] isKindOfClass:NSString.class] ||
        ![row[@"Type"] isEqual:@"Ethernet"] || ![row[@"Hardware"] isEqual:@"Ethernet"]) return nil;
    row[@"Hardware"]=@"AirPort";
    return @{@"Interface":row,@"Order":saved[@"Order"],@"Path":saved[@"Path"]};
}

static BOOL stage(SCPreferencesRef prefs, NSDictionary *record) {
    return SCPreferencesPathSetValue(prefs,(__bridge CFStringRef)record[@"Path"],
                                     (__bridge CFDictionaryRef)record[@"Interface"]) &&
           [snapshot(prefs) isEqual:record];
}

static BOOL model(void) {
    NSArray *all=CFBridgingRelease(SCNetworkInterfaceCopyAll());
    unsigned matches=0;
    for (id item in all) {
        SCNetworkInterfaceRef iface=(__bridge SCNetworkInterfaceRef)item;
        if (![@"en5" isEqual:(__bridge NSString *)SCNetworkInterfaceGetBSDName(iface)]) continue;
        if (++matches!=1 || ![(__bridge NSString *)kSCNetworkInterfaceTypeIEEE80211
                             isEqual:(__bridge NSString *)SCNetworkInterfaceGetInterfaceType(iface)]) return NO;
        NSString *path=[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        SCPreferencesRef scratch=SCPreferencesCreate(NULL,CFSTR("Orchard model"),(__bridge CFStringRef)path);
        if (!scratch) return NO;
        SCNetworkServiceRef s=SCPreferencesGetValue(scratch,kSCPrefNetworkServices) ? NULL :
                              SCNetworkServiceCreate(scratch,iface);
        BOOL ok=s && SCNetworkServiceEstablishDefaultConfiguration(s);
        if (ok) {
            NSString *key=[NSString stringWithFormat:@"/NetworkServices/%@/Interface",SCNetworkServiceGetServiceID(s)];
            NSDictionary *row=(__bridge NSDictionary *)SCPreferencesPathGetValue(scratch,(__bridge CFStringRef)key);
            ok=[row[@"DeviceName"] isEqual:@"en5"] && [row[@"Type"] isEqual:@"Ethernet"] &&
               [row[@"Hardware"] isEqual:@"AirPort"];
        }
        if (s) CFRelease(s);
        CFRelease(scratch);
        if (!ok || [[NSFileManager defaultManager] fileExistsAtPath:path]) return NO;
    }
    return matches==1;
}

static NSData *original(void) {
    int fd=open(receipt,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if (fd<0) return nil;
    struct stat st={};
    NSData *data=nil;
    if (!fstat(fd,&st) && S_ISREG(st.st_mode) && !st.st_uid && !(st.st_mode&077) &&
        st.st_nlink==1 && st.st_size>0 && st.st_size<16384) {
        NSMutableData *bytes=[NSMutableData dataWithLength:(NSUInteger)st.st_size];
        if (read(fd,bytes.mutableBytes,bytes.length)==st.st_size) data=bytes;
    }
    close(fd);
    return data;
}

static BOOL backup(NSDictionary *saved) {
    NSData *bytes=[NSPropertyListSerialization dataWithPropertyList:saved format:NSPropertyListBinaryFormat_v1_0
                                                           options:0 error:NULL];
    if (!bytes.length || bytes.length>=16384) return NO;
    int fd=open(receipt,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if (fd<0) {
        if (errno!=EEXIST) return NO;
        NSData *old=original();
        return old && [[NSPropertyListSerialization propertyListWithData:old options:0 format:NULL
                                                                    error:NULL] isEqual:saved];
    }
    BOOL ok=write(fd,bytes.bytes,bytes.length)==(ssize_t)bytes.length && !fsync(fd);
    return !close(fd) && ok && [original() isEqual:bytes];
}

static BOOL edit(SCPreferencesRef prefs, NSArray *ids, BOOL undo, BOOL review) {
    NSDictionary *before=snapshot(prefs);
    if (!before || ![station() isEqual:ids]) return NO;
    NSDictionary *after=nil;
    if (undo) {
        NSData *bytes=original();
        after=bytes ? [NSPropertyListSerialization propertyListWithData:bytes options:0 format:NULL error:NULL] : nil;
        if (![after isKindOfClass:NSDictionary.class] || ![candidate(after) isEqual:before]) return NO;
    } else {
        after=candidate(before);
        if (!after) return NO;
    }
    // Rehearse both directions within a disposable preferences session. A
    // persistent commit is possible only after exact readback and backup.
    if (!stage(prefs,after) || !stage(prefs,before) || ![station() isEqual:ids]) return NO;
    if (review) {
        puts("Validated AirPort model, service order and inverse edit. Nothing committed.");
        return YES;
    }
    if ((!undo && !backup(before)) || !stage(prefs,after) || ![station() isEqual:ids]) return NO;
    if (!SCPreferencesCommitChanges(prefs)) return NO;
    if (SCPreferencesApplyChanges(prefs) && [snapshot(prefs) isEqual:after]) {
        puts(undo ? "Restored en5 interface metadata." : "Committed en5 Hardware=AirPort. Service IDs and order preserved.");
        return YES;
    }
    BOOL reverted=stage(prefs,before) && SCPreferencesCommitChanges(prefs) && SCPreferencesApplyChanges(prefs);
    puts(reverted ? "Apply failed; restored original service." : "Apply or rollback uncertain. Inspect before any further change.");
    return NO;
}

int main(int argc,const char **argv) {
    @autoreleasepool {
        if (argc!=2) return 2;
        BOOL undo=!strcmp(argv[1],"--restore"), review=!strcmp(argv[1],"--review");
        if (!review && !undo && strcmp(argv[1],"--apply")) return 2;
        if (!review && (getuid() || geteuid() || !isatty(STDIN_FILENO))) return 77;
        NSArray *ids=station();
        if (!ids || !model()) {
            puts("Requires the disconnected Surface en5, a generated AirPort model and en1 primary.");
            return 77;
        }
        SCPreferencesRef prefs=SCPreferencesCreate(NULL,CFSTR("Orchard Marvell service"),NULL);
        if (!prefs) return 77;
        BOOL locked=!review && SCPreferencesLock(prefs,false);
        BOOL ok=(review || locked) && edit(prefs,ids,undo,review);
        if (locked) SCPreferencesUnlock(prefs);
        CFRelease(prefs);
        if (!ok) puts("Service operation not confirmed. Check the saved interface and route.");
        return ok ? 0 : 77;
    }
}
