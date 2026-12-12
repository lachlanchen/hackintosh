// Read AML from IORegistry, or just DMAR for DMA-remapping inspection.
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>

int main(int argc, const char **argv) {
    @autoreleasepool {
        bool stream = argc == 2 && !strcmp(argv[1],"--dmar-stdout");
        bool dmar = stream || (argc == 3 && !strcmp(argv[1],"--dmar"));
        if (!dmar && argc != 2) return 2;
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
        NSURL *dir = stream ? nil : [NSURL fileURLWithPath:@(argv[dmar ? 2 : 1]) isDirectory:YES];
        NSData *selected = nil;
        NSUInteger count = 0;
        for (NSString *key in tables) {
            NSData *blob = tables[key];
            if (![blob isKindOfClass:NSData.class] || blob.length < 36) continue;
            const unsigned char *p = blob.bytes;
            if (dmar ? memcmp(p,"DMAR",4) != 0 : (memcmp(p,"DSDT",4) && memcmp(p,"SSDT",4))) continue;
            uint32_t size = 0;
            memcpy(&size,p+4,sizeof(size));
            if (CFSwapInt32LittleToHost(size) != blob.length) return 1;
            unsigned char sum = 0;
            for (NSUInteger i=0; i<blob.length; ++i) sum += p[i];
            if (sum) { fprintf(stderr,"ACPI checksum mismatch\n"); return 1; }
            if (stream) {
                if (selected || blob.length < 48 || blob.length > 65536) return 1;
                selected = blob;
                continue;
            }
            NSString *name = [NSString stringWithFormat:@"%04lu-%.4s.aml",(unsigned long)count,p];
            NSError *err = nil;
            if (![blob writeToURL:[dir URLByAppendingPathComponent:name]
                          options:NSDataWritingWithoutOverwriting error:&err]) return 1;
            ++count;
        }
        if (stream) {
            if (!selected || fwrite(selected.bytes,1,selected.length,stdout) != selected.length) return 1;
            return fflush(stdout) != 0;
        }
        printf("Read %lu checksum-verified %s tables\n",(unsigned long)count,dmar ? "DMAR" : "AML");
        return dmar ? count != 1 : count == 0;
    }
}
