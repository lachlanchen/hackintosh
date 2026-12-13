// Observation by default. Never accept a register, address, firmware or command buffer.
#include "RequestBoot.h"

int main(int argc, const char **argv) {
    @autoreleasepool {
        bool submit=argc==2 && !strcmp(argv[1],"--map-and-release");
        if (argc!=1 && !submit) return 2;
        bool topology=recordedTable();
        printf("Recorded DMAR: %s\n",topology ? "exact match" : "not confirmed");
        if (!topology || !allowedBoot()) {
            puts("Need the approved mapper boot on AC. No request.");
            return 77;
        }
        io_service_t service=uniqueService("OrchardGP106MemoryTrial");
        if (!service) {
            puts("No unique training-memory service. No request.");
            return 77;
        }
        int status=77;
        bool waiting=[property(service,CFSTR("OrchardTrainingMemoryState")) isEqual:@"waiting-for-local-request"];
        if (!waiting) puts("Not waiting. Do not repeat a request.");
        else if (!submit) {
            puts("Waiting. No PCI or memory request.");
            status=0;
        } else if (geteuid()!=0) {
            puts("Manual local administrator request required.");
            status=1;
        } else {
            kern_return_t rc=IORegistryEntrySetCFProperty(service,CFSTR("QualifyTrainingMemory"),kCFBooleanTrue);
            id state=property(service,CFSTR("OrchardTrainingMemoryState"));
            id code=property(service,CFSTR("OrchardTrainingMemoryStatus"));
            bool ok=rc==KERN_SUCCESS && [state isEqual:@"training-memory-prepared-and-released"] &&
                    [code isKindOfClass:NSNumber.class] && CFGetTypeID((__bridge CFTypeRef)code)==CFNumberGetTypeID() &&
                    [code isEqual:@0];
            puts(ok ? "Prepared, compared and released the mapped image. No GPU execution." :
                      "Result not confirmed. Stop and inspect the read-only GPU audit.");
            status=ok ? 0 : 1;
        }
        IOObjectRelease(service);
        return status;
    }
}
