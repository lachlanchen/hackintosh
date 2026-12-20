// Exercise the service transform without accessing IOKit or preferences.
#include <assert.h>
#define main repairSurfaceService
#import "../tools/repair_wifi_service.m"
#undef main

int main(void) {
    @autoreleasepool {
        assert(idleStatus(@1) && !idleStatus(@YES) && !idleStatus(@3) && !idleStatus(nil));
        NSString *sid=NSUUID.UUID.UUIDString;
        NSArray *order=@[NSUUID.UUID.UUIDString,sid];
        NSDictionary *row=@{@"Hardware":@"Ethernet",@"Type":@"Ethernet",
                            @"UserDefinedName":@"Station",@"DeviceName":@"en5"};
        NSMutableDictionary *saved=[@{@"Interface":row,@"Order":order,@"Path":
            [NSString stringWithFormat:@"/NetworkServices/%@/Interface",sid]} mutableCopy];
        NSDictionary *before=[saved copy], *result=candidate(saved);
        assert([before isEqual:saved] && !candidate(result));
        assert([result[@"Interface"][@"Hardware"] isEqual:@"AirPort"]);
        NSMutableDictionary *inverse=[result[@"Interface"] mutableCopy];
        inverse[@"Hardware"]=@"Ethernet";
        assert([inverse isEqual:row] && [result[@"Path"] isEqual:saved[@"Path"]] &&
               [result[@"Order"] isEqual:order]);
        for (NSString *key in before) {
            [saved removeObjectForKey:key];
            assert(!candidate(saved));
            saved[key]=@1;
            assert(!candidate(saved));
            saved[key]=before[key];
        }
        saved[@"Order"]=order.reverseObjectEnumerator.allObjects;
        assert(!candidate(saved));
        saved[@"Order"]=order;
        for (NSString *key in @[@"Type",@"DeviceName",@"Hardware",@"Extra"]) {
            NSMutableDictionary *other=[row mutableCopy];
            other[key]=@"en1";
            saved[@"Interface"]=other;
            assert(!candidate(saved));
        }
    }
    return 0;
}
