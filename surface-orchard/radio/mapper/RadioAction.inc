// SPDX-License-Identifier: MIT
// Same admission and completion sequence for the local helper and the
// host-only test. All device calls are provided by the including file.
static bool environment(io_service_t gpu,io_service_t radio) {
    return recordedTable() && allowedBoot() && fallbackReady() &&
        absent("MarvellW8897Controller") && absent("OrchardFrontVideo") &&
        absent("OrchardCameraUserClient") && absent("OrchardFrontVideoClient") &&
        sameService("OrchardGP106Qualification",gpu) && snapshot(gpu)==Released &&
        sameService("OrchardRadioQualification",radio);
}

static int run(io_service_t gpu,io_service_t radio,bool request) {
    if (!gpu || !radio || !environment(gpu,radio)) {
#ifdef ORCHARD_INVENTORY_ONLY
        puts("Need the isolated host mapping boot and a complete GTX inventory. No request.");
#else
        puts("Need the isolated host mapping boot and a completed capacity check. No request.");
#endif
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
