// SPDX-License-Identifier: MIT
// A separate action, permitted only after the capacity trial has ended.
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

static bool environment(io_service_t gpu,io_service_t radio) {
    return recordedTable() && allowedBoot() && fallbackReady() &&
        absent("MarvellW8897Controller") && absent("OrchardFrontVideo") &&
        absent("OrchardCameraUserClient") && absent("OrchardFrontVideoClient") &&
        sameService("OrchardGP106Qualification",gpu) && snapshot(gpu)==Released &&
        sameService("OrchardRadioQualification",radio);
}

static int run(io_service_t gpu,io_service_t radio,bool request) {
    if (!gpu || !radio || !environment(gpu,radio)) {
        puts("Need the isolated host mapping boot and a completed capacity check. No request.");
        return 77;
    }
    const RadioReport before=inspectRadio(radio);
    if (!request) {
        if (before==RadioWaiting) puts("Waiting for a local radio host check. No request.");
        else if (before==RadioReleased) puts("Radio host span already checked and released. No request.");
        else puts("Unexpected radio state. No request.");
        return before==RadioStop ? 77 : 0;
    }
    if (before!=RadioWaiting || geteuid()!=0 || !isatty(STDIN_FILENO) ||
        !environment(gpu,radio) || inspectRadio(radio)!=before) {
        puts("Need an unused trial, root terminal, AC, panel and independent network. No request.");
        return 77;
    }
    kern_return_t result=IORegistryEntrySetCFProperty(radio,CFSTR("Check8897HostMapping"),kCFBooleanTrue);
    if (result!=KERN_SUCCESS || !environment(gpu,radio) || inspectRadio(radio)!=RadioReleased) {
        puts("Radio check not confirmed. Stop and inspect. Never repeat it.");
        return 1;
    }
    puts("Radio host span checked and released. No radio firmware, device transfer or Wi-Fi.");
    return 0;
}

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
