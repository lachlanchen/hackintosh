// Send only a fresh text fixture through Apple's own recipient chooser.
#import <AppKit/AppKit.h>
#import <errno.h>
#import <unistd.h>

enum { Unavailable=80, Cancelled, TransportTimeout, ConnectionFailed, PanelFailed, NoCallback };

// Never inspect userInfo or format an NSError: those can contain peer
// names and file URLs. A cancellation does not identify who cancelled.
static int failure(NSError *error) {
    NSString *domain=error.domain;
    NSInteger code=error.code;
    if ([domain isEqualToString:NSCocoaErrorDomain] && code==NSUserCancelledError) return Cancelled;
    if ([domain isEqualToString:NSURLErrorDomain]) {
        if (code==NSURLErrorCancelled) return Cancelled;
        if (code==NSURLErrorTimedOut) return TransportTimeout;
        if (code==NSURLErrorCannotConnectToHost || code==NSURLErrorNetworkConnectionLost)
            return ConnectionFailed;
    }
    if ([domain isEqualToString:NSPOSIXErrorDomain]) {
        if (code==ETIMEDOUT) return TransportTimeout;
        if (code==EHOSTUNREACH || code==ENETUNREACH || code==ECONNRESET || code==ECONNREFUSED)
            return ConnectionFailed;
    }
    return PanelFailed;
}

@interface OrchardShare : NSObject<NSApplicationDelegate, NSSharingServiceDelegate>
@property(strong) NSWindow *window;
@property(strong) NSSharingService *service;
@property(strong) NSURL *file;
@property int status;
@property BOOL finished;
@end

@implementation OrchardShare
- (void)finish:(int)status {
    if (self.finished) return;
    self.finished = YES;
    self.status = status;
    [NSApp stop:nil];
}
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 540, 360)
                                             styleMask:NSWindowStyleMaskTitled
                                               backing:NSBackingStoreBuffered defer:NO];
    self.window.title = @"Orchard AirDrop Test";
    [self.window center];
    [self.window makeKeyAndOrderFront:nil];
    [NSApp activate];
    self.service.delegate = self;
    [self.service performWithItems:@[self.file]];
    [NSTimer scheduledTimerWithTimeInterval:180 repeats:NO block:^(__unused NSTimer *timer) {
        [self finish:NoCallback];
    }];
}

- (NSWindow *)sharingService:(NSSharingService *)service sourceWindowForShareItems:(NSArray *)items
         sharingContentScope:(NSSharingContentScope *)scope {
    return self.window;
}

- (void)sharingService:(NSSharingService *)service didShareItems:(NSArray *)items {
    // Even dismissing a failed send can result in this callback.
    if (service && service==self.service) [self finish:0];
}

- (void)sharingService:(NSSharingService *)service didFailToShareItems:(NSArray *)items error:(NSError *)error {
    if (service && service==self.service) [self finish:failure(error)];
}
@end

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        if (argc != 2 || getuid() == 0 || getuid() != geteuid()) return 77;
        BOOL check = strcmp(argv[1], "--available") == 0;
        BOOL paired = !strcmp(argv[1], "--return-panel");
        if (!check && !paired && strcmp(argv[1], "--panel")) return 77;
        char label[19] = {};
        size_t length = paired ? 18 : 9;
        if (fread(label, 1, sizeof(label), stdin) != length || !feof(stdin)) return 77;
        for (size_t i = 0; i < length; ++i)
            if (i % 9 == 4 ? label[i] != '-' : label[i] < 'A' || label[i] > 'Z') return 77;

        NSURL *dir = NSBundle.mainBundle.executableURL.URLByDeletingLastPathComponent;
        OrchardShare *probe = [OrchardShare new];
        probe.status = 77;
        NSString *name = paired ? [NSString stringWithFormat:@"Orchard-AirDrop-%s.txt", label + 9]
                                : @"Orchard-AirDrop-Test.txt";
        label[9] = 0;
        probe.file = [dir URLByAppendingPathComponent:name];
        NSString *line = [NSString stringWithFormat:@"Orchard AirDrop check: %s\n", label];
        NSData *data = [line dataUsingEncoding:NSUTF8StringEncoding];
        if (![data writeToURL:probe.file options:NSDataWritingWithoutOverwriting error:nil]) return 77;

        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        probe.service = [NSSharingService sharingServiceNamed:NSSharingServiceNameSendViaAirDrop];
        if (![probe.service canPerformWithItems:@[probe.file]]) return Unavailable;
        if (check) return 0;
        NSApp.delegate = probe;
        [NSApp run];
        return probe.status;
    }
}
