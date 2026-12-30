#define main unusedShareMain
#import "../tools/share_test.m"
#undef main
#include <assert.h>

@interface PrivateError : NSError
@end
@implementation PrivateError
- (NSDictionary *)userInfo { abort(); }
- (NSString *)localizedDescription { abort(); }
@end

static NSError *sample(NSString *domain, NSInteger code) {
    return [PrivateError errorWithDomain:domain code:code userInfo:nil];
}

int main(void) {
    @autoreleasepool {
        assert(failure(nil)==PanelFailed);
        assert(failure(sample(NSCocoaErrorDomain,NSUserCancelledError))==Cancelled);
        assert(failure(sample(NSURLErrorDomain,NSURLErrorCancelled))==Cancelled);
        assert(failure(sample(NSURLErrorDomain,NSURLErrorTimedOut))==TransportTimeout);
        assert(failure(sample(NSPOSIXErrorDomain,ETIMEDOUT))==TransportTimeout);
        assert(failure(sample(NSPOSIXErrorDomain,EHOSTUNREACH))==ConnectionFailed);
        assert(failure(sample(NSURLErrorDomain,NSURLErrorNetworkConnectionLost))==ConnectionFailed);
        assert(failure(sample(@"Other",NSURLErrorCancelled))==PanelFailed);
        assert(failure(sample(NSURLErrorDomain,EHOSTUNREACH))==PanelFailed);
        OrchardShare *probe=[OrchardShare new];
        // Only the delegate identity is used; do not create an application or open a chooser.
        NSSharingService *sender=(id)[NSObject new], *other=(id)[NSObject new];
        probe.service=sender;
        [probe sharingService:other didShareItems:@[]];
        assert(!probe.finished);
        [probe sharingService:sender didFailToShareItems:@[] error:sample(NSPOSIXErrorDomain,ECONNRESET)];
        [probe sharingService:sender didShareItems:@[]];
        [probe finish:NoCallback];
        assert(probe.finished && probe.status==ConnectionFailed);
        probe=[OrchardShare new];
        probe.service=sender;
        [probe finish:NoCallback];
        [probe sharingService:sender didShareItems:@[]];
        assert(probe.status==NoCallback);
    }
}
