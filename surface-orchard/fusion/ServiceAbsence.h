// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <IOKit/IOKitLib.h>
#include <stdbool.h>

// IOServiceGetMatchingServices consumes the dictionary. Success with a
// null iterator means no matches, not a failed or invalidated iterator.
static bool serviceAbsent(const char *name) {
    CFMutableDictionaryRef request=IOServiceMatching(name);
    io_iterator_t it=IO_OBJECT_NULL;
    if (!request || IOServiceGetMatchingServices(kIOMainPortDefault,request,&it)!=KERN_SUCCESS)
        return false;
    if (!it) return true;
    io_service_t first=IOIteratorNext(it);
    bool empty=!first && IOIteratorIsValid(it);
    if (first) IOObjectRelease(first);
    IOObjectRelease(it);
    return empty;
}
