// Read AML exported by IORegistry. Never evaluate control methods or dump non-AML tables.
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>

int main(int argc, const char **argv) {
    @autoreleasepool {
        if (argc != 2) return 2;
        io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault,
                                                          IOServiceMatching("AppleACPIPlatformExpert"));
        if (!service) return 1;
        id tables = CFBridgingRelease(IORegistryEntryCreateCFProperty(service, CFSTR("ACPI Tables"),
                                                                      kCFAllocatorDefault, 0));
        IOObjectRelease(service);
        if (![tables isKindOfClass:NSDictionary.class]) {
            fprintf(stderr, "ACPI tables unavailable to this process\n");
            return 1;
        }
        NSURL *dir = [NSURL fileURLWithPath:@(argv[1]) isDirectory:YES];
        NSUInteger count = 0;
        for (NSString *key in tables) {
            NSData *blob = tables[key];
            if (![blob isKindOfClass:NSData.class] || blob.length < 36) continue;
            const unsigned char *p = blob.bytes;
            if (memcmp(p,"DSDT",4) && memcmp(p,"SSDT",4)) continue;
            uint32_t size = 0;
            memcpy(&size,p+4,sizeof(size));
            if (CFSwapInt32LittleToHost(size) != blob.length) return 1;
            unsigned char sum = 0;
            for (NSUInteger i=0; i<blob.length; ++i) sum += p[i];
            if (sum) { fprintf(stderr,"AML checksum mismatch\n"); return 1; }
            NSString *name = [NSString stringWithFormat:@"%04lu-%.4s.aml",(unsigned long)count,p];
            NSError *err = nil;
            if (![blob writeToURL:[dir URLByAppendingPathComponent:name]
                          options:NSDataWritingWithoutOverwriting error:&err]) return 1;
            ++count;
        }
        printf("Read %lu checksum-verified AML tables\n",(unsigned long)count);
        return count == 0;
    }
}
