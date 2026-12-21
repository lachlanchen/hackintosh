// Manual one-shot checks only. Never start a sensor stream or the emitter.
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#ifdef ORCHARD_IR_LOCAL
#include "IRLocal.h"
#endif

static int matches(io_service_t s, CFStringRef key, CFStringRef expected) {
    CFTypeRef value=IORegistryEntryCreateCFProperty(s,key,kCFAllocatorDefault,0);
    int match=value && CFGetTypeID(value)==CFStringGetTypeID() && CFEqual(value,expected);
    if (value) CFRelease(value);
    return match;
}

static int check(io_service_t s,int pulse,int standby) {
    CFStringRef light=CFSTR("InfraredLightStatus"), ir=CFSTR("InfraredIDStatus");
    CFStringRef cycled=CFSTR("white indicator GPIO cycled");
    CFStringRef confirmed=CFSTR("OV7251 standby; SC_REG5 zero");
    if (!pulse && !standby) {
        if (matches(s,light,CFSTR("idle")) && matches(s,ir,CFSTR("idle")))
            puts("Indicator test waiting. No request.");
        else if (matches(s,light,cycled) && matches(s,ir,CFSTR("idle")))
            puts("Indicator GPIO cycled. Physical light must be confirmed separately.");
        else if (matches(s,light,cycled) && matches(s,ir,confirmed))
            puts("Standby readback complete. No IR video test.");
        else {
            puts("IR guard missing or state unexpected. No request.");
            return 77;
        }
        return 0;
    }
    if (geteuid()!=0 || !isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) ||
        !matches(s,light,pulse ? CFSTR("idle") : cycled) || !matches(s,ir,CFSTR("idle"))) {
        puts("Require the matching idle phase and a local administrator terminal.");
        return 77;
    }
    if (standby) {
#ifdef ORCHARD_IR_LOCAL
        if (!irConfirm(CFSTR("Orchard Camera: white indicator"),
                CFSTR("Did only the white front light turn on, then go out? Both lights must be off. Confirm to check sensor standby and a test pattern. No photo or infrared emitter."),
                CFSTR("Only white, now off")) ||
            !matches(s,light,cycled) || !matches(s,ir,CFSTR("idle"))) return 77;
#else
        char response[32];
        fputs("Only if the front WHITE light came on alone and went off, type WHITE then Return: ",stdout);
        fflush(stdout);
        if (!fgets(response,sizeof(response),stdin) || strcmp(response,"WHITE\n")) return 77;
#endif
    } else {
#ifdef ORCHARD_IR_LOCAL
        if (!irConfirm(CFSTR("Orchard Camera: indicator check"),
                CFSTR("Select Surface Infrared Camera in Orchard Camera and leave it stopped. Save work. With the screen visible and both camera lights off, watch the front white light. No capture yet."),
                CFSTR("Test white light")) ||
            !matches(s,light,CFSTR("idle")) || !matches(s,ir,CFSTR("idle"))) return 77;
#endif
        puts("Watch the front white camera light. No sensor power requested.");
        fflush(stdout);
    }
    CFStringRef action=pulse ? CFSTR("TestIRWhiteIndicator") : CFSTR("CheckStandbyAfterWhiteLight");
    if (IORegistryEntrySetCFProperty(s,action,kCFBooleanTrue)!=KERN_SUCCESS ||
        !matches(s,light,cycled) || !matches(s,ir,pulse ? CFSTR("idle") : confirmed)) {
        puts("Unconfirmed. Do not retry; check the physical indicator.");
        return 1;
    }
    puts(pulse ? "GPIO cycle complete. Verify the physical white light separately."
               : "OV7251 standby, output pads read disabled. No stream or illumination test.");
    return 0;
}

int main(int argc,char **argv) {
#ifdef ORCHARD_IR_LOCAL
    if (argc==2 && !strcmp(argv[1],"--check-console")) return irConsole() ? 0 : 77;
#endif
    int pulse=argc==2 && !strcmp(argv[1],"--pulse");
    int standby=argc==2 && !strcmp(argv[1],"--standby");
    if (argc!=1 && !pulse && !standby) return 2;
    io_iterator_t it=0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("OrchardFrontVideo"),&it)
            !=KERN_SUCCESS || !it) return 77;
    io_service_t service=IOIteratorNext(it),extra=IOIteratorNext(it);
    int rc=service && !extra && IOIteratorIsValid(it) ? check(service,pulse,standby) : 77;
    if (extra) IOObjectRelease(extra);
    if (service) IOObjectRelease(service);
    IOObjectRelease(it);
    return rc;
}
