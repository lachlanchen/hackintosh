// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGSession.h>
#include <sys/types.h>

static inline bool orchardConsoleSession(CFDictionaryRef session, uid_t owner)
{
    if (!owner || !session ||
        CFDictionaryGetValue(session, kCGSessionOnConsoleKey) != kCFBooleanTrue ||
        CFDictionaryGetValue(session, kCGSessionLoginDoneKey) != kCFBooleanTrue) return false;
    CFTypeRef locked = CFDictionaryGetValue(session, CFSTR("CGSSessionScreenIsLocked"));
    CFTypeRef uid = CFDictionaryGetValue(session, kCGSessionUserIDKey);
    int64_t current = 0;
    return (!locked || locked == kCFBooleanFalse) && uid && CFGetTypeID(uid) == CFNumberGetTypeID() &&
           !CFNumberIsFloatType(uid) && CFNumberGetValue(uid, kCFNumberSInt64Type, &current) && current == owner;
}
