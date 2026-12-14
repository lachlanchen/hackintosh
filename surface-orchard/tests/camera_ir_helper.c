// SPDX-License-Identifier: GPL-2.0-only
// Compile the real CLI against CoreFoundation and a simulated registry, not IOKit.
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum { Iter=11, Camera=21 };
static struct {
    unsigned matches, cursor, releases, reads, writes, fault;
    bool root, ttyIn, ttyOut, stale, refuse, omitResult, passed;
} sim;

static kern_return_t services(const char *name,io_iterator_t *it) {
    assert(!strcmp(name,"OrchardFrontVideo"));
    *it=Iter;
    return KERN_SUCCESS;
}
static io_object_t next(io_iterator_t it) {
    assert(it==Iter && sim.cursor<2);
    unsigned i=sim.cursor++;
    return i<sim.matches ? Camera+i : 0;
}
static bool valid(io_iterator_t it) {
    assert(it==Iter);
    return !sim.stale;
}
static void release(io_object_t obj) {
    assert(obj==Iter || obj==Camera || obj==Camera+1);
    ++sim.releases;
}
static CFTypeRef readProp(io_service_t service,CFStringRef key) {
    assert(service==Camera && sim.matches==1);
    if (++sim.reads==sim.fault) return CFRetain(kCFBooleanFalse);
    if (CFEqual(key,CFSTR("CFBundleIdentifier"))) return CFRetain(CFSTR("art.lazying.driver.OrchardFrontVideo"));
    if (CFEqual(key,CFSTR("FrontCaptureStatus")) || CFEqual(key,CFSTR("RearCaptureStatus")))
        return CFRetain(CFSTR("idle"));
    if (CFEqual(key,CFSTR("InfraredLightStatus"))) return CFRetain(CFSTR("white indicator GPIO cycled"));
    if (CFEqual(key,CFSTR("InfraredIDStatus"))) return CFRetain(CFSTR("OV7251 standby; SC_REG5 zero"));
    assert(CFEqual(key,CFSTR("InfraredPatternStatus")));
    return CFRetain(sim.passed ? CFSTR("OV7251 vertical bars verified") : CFSTR("awaiting local request"));
}
static kern_return_t writeProp(io_service_t service,CFStringRef key,CFTypeRef value) {
    assert(service==Camera && sim.matches==1 && sim.root && sim.ttyIn && sim.ttyOut);
    assert(CFEqual(key,CFSTR("TestIRVerticalPattern")) && value==kCFBooleanTrue);
    assert(!sim.passed && ++sim.writes==1);
    if (sim.refuse) return KERN_FAILURE;
    sim.passed=!sim.omitResult;
    return KERN_SUCCESS;
}

#define IOServiceMatching(name) name
#define IOServiceGetMatchingServices(port,name,it) services(name,it)
#define IOIteratorNext next
#define IOIteratorIsValid valid
#define IOObjectRelease release
#define IORegistryEntryCreateCFProperty(s,k,a,o) readProp(s,k)
#define IORegistryEntrySetCFProperty writeProp
#define geteuid() (!sim.root)
#define isatty(fd) ((fd)==STDIN_FILENO ? sim.ttyIn : sim.ttyOut)
#define puts(msg) ((void)sizeof(msg))
#define main ir_helper
#include "../camera/tools/ir_pattern.c"
#undef main
#undef puts

static void reset(void) {
    memset(&sim,0,sizeof(sim));
    sim.matches=1;
    sim.root=sim.ttyIn=sim.ttyOut=true;
}
static void check(int argc,int result,unsigned writes) {
    char *argv[]={"ir-pattern","--bars","unexpected",NULL};
    assert(ir_helper(argc,argv)==result);
    assert(sim.writes==writes && sim.releases==(argc>2 ? 0 : sim.matches+1));
}
int main(void) {
    reset(); check(3,2,0);
    reset(); check(1,0,0);
    reset(); sim.passed=true; check(1,0,0);
    reset(); sim.passed=true; check(2,77,0);
    reset(); sim.matches=0; check(2,77,0);
    reset(); sim.matches=2; check(2,77,0);
    reset(); sim.stale=true; check(2,77,0);
    reset(); sim.root=false; check(2,77,0);
    reset(); sim.ttyIn=false; check(2,77,0);
    reset(); sim.ttyOut=false; check(2,77,0);
    reset(); sim.refuse=true; check(2,1,1);
    reset(); sim.omitResult=true; check(2,1,1);
    reset(); check(2,0,1);
    assert(sim.reads==18);
    for (unsigned n=1;n<=18;++n) {
        reset();
        sim.fault=n;
        check(2,n<=12 ? 77 : 1,n<=12 ? 0 : 1);
    }
    puts("IR helper: one fixed request; 18 bad registry reads and 12 alternate paths checked. No IOKit.");
}
