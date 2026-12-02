// Inspect the selected BSD interface without scanning, reading passwords or changing linkage.
#import <CoreWLAN/CoreWLAN.h>
#import <SystemConfiguration/SystemConfiguration.h>
#include <net/if.h>
#include <stdio.h>

int main(int argc, const char **argv) {
    @autoreleasepool {
        if (argc != 2 || !if_nametoindex(argv[1])) return 2;
        NSString *target = [NSString stringWithUTF8String:argv[1]];
        NSArray *all = CFBridgingRelease(SCNetworkInterfaceCopyAll());
        NSString *type = nil;
        for (id object in all) {
            SCNetworkInterfaceRef iface = (__bridge SCNetworkInterfaceRef)object;
            if ([target isEqualToString:(__bridge NSString *)SCNetworkInterfaceGetBSDName(iface)])
                type = (__bridge NSString *)SCNetworkInterfaceGetInterfaceType(iface);
        }
        NSArray *names = [[CWWiFiClient sharedWiFiClient] interfaceNames];
        printf("SystemConfiguration type: %s\n", type ? type.UTF8String : "not published");
        printf("Marvell BSD interface in CoreWLAN: %s\n",
               !names ? "interface list unavailable" : [names containsObject:target] ? "yes" : "no");
        printf("System awdl0 exists: %s (not a peer or transfer test)\n", if_nametoindex("awdl0") ? "yes" : "no");
    }
    return 0;
}
