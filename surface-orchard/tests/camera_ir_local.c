// SPDX-License-Identifier: GPL-2.0-only
#include "../camera/tools/IRLocal.h"
#include <assert.h>

int main(void)
{
    // Exercise the decision logic only, without showing a prompt or opening a device.
    (void)&irConfirm;
    CFMutableDictionaryRef s = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks);
    int owner = 501;
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberIntType, &owner);
    assert(!orchardConsoleSession(NULL, owner));
    CFDictionarySetValue(s, kCGSessionUserIDKey, number);
    CFDictionarySetValue(s, kCGSessionOnConsoleKey, kCFBooleanTrue);
    assert(!orchardConsoleSession(s, owner));
    CFDictionarySetValue(s, kCGSessionLoginDoneKey, kCFBooleanTrue);
    assert(orchardConsoleSession(s, owner));
    assert(!orchardConsoleSession(s, owner + 1));
    assert(!orchardConsoleSession(s, 0));
    CFDictionarySetValue(s, CFSTR("CGSSessionScreenIsLocked"), kCFBooleanTrue);
    assert(!orchardConsoleSession(s, owner));
    CFDictionarySetValue(s, CFSTR("CGSSessionScreenIsLocked"), kCFBooleanFalse);
    assert(orchardConsoleSession(s, owner));
    CFDictionarySetValue(s, kCGSessionOnConsoleKey, kCFBooleanFalse);
    assert(!orchardConsoleSession(s, owner));
    CFDictionarySetValue(s, kCGSessionOnConsoleKey, kCFBooleanTrue);
    CFDictionarySetValue(s, kCGSessionUserIDKey, CFSTR("501"));
    assert(!orchardConsoleSession(s, owner));
    CFRelease(number);
    CFRelease(s);

    const CFOptionFlags allow = kCFUserNotificationAlternateResponse;
    assert(orchardLocalAccepted(501, 501, 1, 2, 0, allow));
    assert(!orchardLocalAccepted(501, 501, 1, 2, 0, kCFUserNotificationDefaultResponse));
    assert(!orchardLocalAccepted(501, 501, 1, 2, 0, kCFUserNotificationOtherResponse));
    assert(!orchardLocalAccepted(501, 501, 1, 2, 0, kCFUserNotificationCancelResponse));
    assert(!orchardLocalAccepted(501, 501, 1, 2, 0, 0x100 | allow));
    assert(!orchardLocalAccepted(501, 501, 1, 2, -1, allow));
    assert(!orchardLocalAccepted(501, 502, 1, 2, 0, allow));
    assert(!orchardLocalAccepted(0, 0, 1, 2, 0, allow));
    assert(!orchardLocalAccepted(501, 501, 0, 2, 0, allow));
    assert(!orchardLocalAccepted(501, 501, 2, 1, 0, allow));
    assert(!orchardLocalAccepted(501, 501, 1, 35000000001ULL, 0, allow));
    return 0;
}
