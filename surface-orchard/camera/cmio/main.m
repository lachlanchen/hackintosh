#import "FrontProvider.h"
#include <stdio.h>
#include <string.h>

int main(int argc,const char **argv) {
    @autoreleasepool {
        OrchardFrontInput *input=[OrchardFrontInput new];
        // This mode never constructs a CMIO provider, opens a user client or starts capture.
        if (argc==2 && !strcmp(argv[1],"--inventory")) {
            puts(input.available ? "Front scene transport: present (not opened)"
                                 : "Front scene transport: absent; no camera to publish");
            return 0;
        }
        if (argc!=1) return 2;
        dispatch_queue_t queue=dispatch_queue_create("art.lazying.orchard.front",DISPATCH_QUEUE_SERIAL);
        __attribute__((objc_precise_lifetime)) OrchardFrontProvider *source=
            [[OrchardFrontProvider alloc] initWithInput:input queue:queue];
        if (!source) return 1;
        [CMIOExtensionProvider startServiceWithProvider:source.provider];
        CFRunLoopRun();
    }
    return 0;
}
