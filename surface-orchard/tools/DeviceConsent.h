// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ConsoleSession.h"
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// Require the same unlocked desktop before and after an explicit non-default choice.
static uid_t orchardLocalUser(void)
{
    struct stat console;
    if (stat("/dev/console", &console) || !S_ISCHR(console.st_mode) ||
        !console.st_uid || (getuid() && getuid() != console.st_uid)) return 0;
    CFDictionaryRef session = CGSessionCopyCurrentDictionary();
    bool ok = orchardConsoleSession(session, console.st_uid);
    if (session) CFRelease(session);
    return ok ? console.st_uid : 0;
}

static bool orchardLocalAccepted(uid_t before, uid_t after, uint64_t began, uint64_t end,
                       SInt32 error, CFOptionFlags choice)
{
    return before && before == after && began && end > began && end - began < 35000000000ULL &&
           !error && choice == kCFUserNotificationAlternateResponse;
}

static inline bool orchardLocalConfirm(int terminal, CFStringRef title, CFStringRef text, CFStringRef button)
{
    uid_t user = orchardLocalUser();
    if (!user || !isatty(STDIN_FILENO) || !isatty(terminal) ||
        tcgetpgrp(STDIN_FILENO) != getpgrp()) return false;
    CFOptionFlags choice = kCFUserNotificationCancelResponse;
    uint64_t began = clock_gettime_nsec_np(CLOCK_MONOTONIC);
    SInt32 error = CFUserNotificationDisplayAlert(35, kCFUserNotificationCautionAlertLevel,
        NULL, NULL, NULL, title, text, CFSTR("Cancel"), button, NULL, &choice);
    return tcgetpgrp(STDIN_FILENO) == getpgrp() &&
           orchardLocalAccepted(user, orchardLocalUser(), began, clock_gettime_nsec_np(CLOCK_MONOTONIC), error, choice);
}
