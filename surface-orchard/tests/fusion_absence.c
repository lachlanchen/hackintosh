// SPDX-License-Identifier: GPL-2.0-only
// Exercise the SDK's two empty outcomes separately from a failed lookup.
#include <IOKit/IOKitLib.h>
#include <assert.h>
#include <stdbool.h>

static enum { MissingDict, Failed, NoIterator, Empty, Invalid, Present } mode;
static unsigned calls, releases;

static CFMutableDictionaryRef match(const char *name) {
    assert(name);
    return mode==MissingDict ? NULL : (CFMutableDictionaryRef)&mode;
}
static kern_return_t lookup(mach_port_t port,CFMutableDictionaryRef dict,io_iterator_t *it) {
    assert(dict && port==kIOMainPortDefault);
    ++calls;
    if (mode==Failed) return KERN_FAILURE;
    *it=mode==NoIterator ? IO_OBJECT_NULL : 7;
    return KERN_SUCCESS;
}
static io_service_t next(io_iterator_t it) {
    assert(it==7);
    return mode==Present ? 11 : IO_OBJECT_NULL;
}
static bool valid(io_iterator_t it) {
    assert(it==7);
    return mode!=Invalid;
}
static void release(io_object_t object) {
    assert(object==7 || object==11);
    ++releases;
}
#define IOServiceMatching match
#define IOServiceGetMatchingServices lookup
#define IOIteratorNext next
#define IOIteratorIsValid valid
#define IOObjectRelease release
#include "../fusion/ServiceAbsence.h"

int main(void) {
    for (mode=MissingDict;mode<=Present;mode++) {
        calls=releases=0;
        assert(serviceAbsent("TestService")==(mode==NoIterator || mode==Empty));
        assert(calls==(mode==MissingDict ? 0u : 1u));
        assert(releases==(mode==Present ? 2u : mode>=Empty ? 1u : 0u));
    }
}
