// SPDX-License-Identifier: MIT
// A separate action, permitted only after the selected GPU check succeeded.
#define ORCHARD_CAPACITY_ONLY 1
#include "../../gpu/gp106/RequestEnvironment.h"
#include "RadioReport.h"

static NSDictionary *properties(io_registry_entry_t service) {
    CFMutableDictionaryRef result=NULL;
    if (IORegistryEntryCreateCFProperties(service,&result,NULL,0)!=KERN_SUCCESS) return nil;
    return CFBridgingRelease(result);
}

static RadioReport inspectRadio(io_service_t service) {
    io_registry_entry_t pci=IO_OBJECT_NULL;
    if (IORegistryEntryGetParentEntry(service,kIOServicePlane,&pci)!=KERN_SUCCESS) return RadioStop;
    RadioReport state=RadioStop;
    if (IOObjectConformsTo(pci,"IOPCIDevice"))
        state=radioReport(properties(service),properties(pci));
    IOObjectRelease(pci);
    return state;
}

static bool absent(const char *name) {
    io_iterator_t it=IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching(name),&it)!=KERN_SUCCESS)
        return false;
    io_service_t service=IOIteratorNext(it);
    bool none=!service && IOIteratorIsValid(it);
    if (service) IOObjectRelease(service);
    IOObjectRelease(it);
    return none;
}

static bool sameService(const char *name,io_service_t expected) {
    io_service_t current=uniqueService(name);
    if (!current) return false;
    bool same=IOObjectIsEqualTo(current,expected);
    IOObjectRelease(current);
    return same;
}

#include "RadioAction.inc"

int main(int argc,const char **argv) {
    @autoreleasepool {
        bool request=argc==2 && !strcmp(argv[1],"--check-radio-host");
        if (argc!=1 && !request) return 2;
        io_service_t gpu=uniqueService("OrchardGP106Qualification");
        io_service_t radio=uniqueService("OrchardRadioQualification");
        int status=run(gpu,radio,request);
        if (radio) IOObjectRelease(radio);
        if (gpu) IOObjectRelease(gpu);
        return status;
    }
}
