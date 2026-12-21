// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGSession.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// These buttons replace typing, not the physical indicator or the viewer click.
static bool irConsoleSession(CFDictionaryRef session, uid_t owner)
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

static uid_t irConsole(void)
{
    struct stat console;
    if (stat("/dev/console", &console) || !S_ISCHR(console.st_mode) ||
        !console.st_uid || (getuid() && getuid() != console.st_uid)) return 0;
    CFDictionaryRef session = CGSessionCopyCurrentDictionary();
    bool ok = irConsoleSession(session, console.st_uid);
    if (session) CFRelease(session);
    return ok ? console.st_uid : 0;
}

static bool irAccepted(uid_t before, uid_t after, uint64_t began, uint64_t end,
                       SInt32 error, CFOptionFlags choice)
{
    return before && before == after && began && end > began && end - began < 35000000000ULL &&
           !error && choice == kCFUserNotificationAlternateResponse;
}

static bool irConfirm(CFStringRef title, CFStringRef text, CFStringRef button)
{
    uid_t user = irConsole();
    if (!user || !isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) ||
        tcgetpgrp(STDIN_FILENO) != getpgrp()) return false;
    CFOptionFlags choice = kCFUserNotificationCancelResponse;
    uint64_t began = clock_gettime_nsec_np(CLOCK_MONOTONIC);
    SInt32 error = CFUserNotificationDisplayAlert(35, kCFUserNotificationCautionAlertLevel,
        NULL, NULL, NULL, title, text, CFSTR("Cancel"), button, NULL, &choice);
    return tcgetpgrp(STDIN_FILENO) == getpgrp() &&
           irAccepted(user, irConsole(), began, clock_gettime_nsec_np(CLOCK_MONOTONIC), error, choice);
}
