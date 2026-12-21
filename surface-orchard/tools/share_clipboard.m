// SPDX-License-Identifier: GPL-2.0-only
// A person pastes the returned word into a local dialog. Never poll or read the pasteboard.
#import <AppKit/AppKit.h>
#include "ConsoleSession.h"
#include <unistd.h>

static bool active(void) {
    CFDictionaryRef session = CGSessionCopyCurrentDictionary();
    bool ok = orchardConsoleSession(session, getuid());
    if (session) CFRelease(session);
    return ok;
}

static bool accepted(uint64_t start, uint64_t end, unsigned seconds, SInt32 error, CFOptionFlags reply) {
    return !error && reply == kCFUserNotificationAlternateResponse && start && end > start &&
           end - start < seconds * 1000000000ULL;
}

static bool approve(void) {
    CFOptionFlags reply = kCFUserNotificationCancelResponse;
    uint64_t start = clock_gettime_nsec_np(CLOCK_MONOTONIC);
    SInt32 error = CFUserNotificationDisplayAlert(45, kCFUserNotificationCautionAlertLevel,
        NULL, NULL, NULL, CFSTR("Orchard: Universal Clipboard"),
        CFSTR("Replace the Mac clipboard with a new test word and label? The previous clipboard will not be saved. Have a blank note ready on your iPhone or iPad."),
        CFSTR("Cancel"), CFSTR("Copy Test Text"), NULL, &reply);
    return accepted(start, clock_gettime_nsec_np(CLOCK_MONOTONIC), 45, error, reply);
}

static bool matches(CFStringRef answer, NSString *word) {
    return answer && CFGetTypeID(answer) == CFStringGetTypeID() && CFEqual(answer, (__bridge CFStringRef)word);
}

enum { CopyFailed=71, NotReceived=72, NotReturned=73, DifferentWord=74 };

static int receipt(uint64_t start,uint64_t end,SInt32 error,CFOptionFlags reply,
                   bool present,CFStringRef answer,NSString *word) {
    if (!present || error || !start || end<=start || end-start>=120000000000ULL) return NotReturned;
    if (reply==kCFUserNotificationOtherResponse) return NotReceived;
    if (reply!=kCFUserNotificationAlternateResponse) return NotReturned;
    return matches(answer,word) ? 0 : DifferentWord;
}

static int returned(NSString *word) {
    NSDictionary *fields = @{
        (__bridge NSString *)kCFUserNotificationAlertHeaderKey: @"Orchard: Return the test word",
        (__bridge NSString *)kCFUserNotificationAlertMessageKey:
            @"Paste now in Notes on your nearby iPhone or iPad. If the test appears, copy only the eight letters after the colon there, then paste them below within two minutes.",
        (__bridge NSString *)kCFUserNotificationTextFieldTitlesKey: @[@"Test word"],
        (__bridge NSString *)kCFUserNotificationDefaultButtonTitleKey: @"Cancel",
        (__bridge NSString *)kCFUserNotificationAlternateButtonTitleKey: @"Check",
        (__bridge NSString *)kCFUserNotificationOtherButtonTitleKey: @"No Test Text"
    };
    SInt32 error = 0;
    CFOptionFlags reply = kCFUserNotificationCancelResponse;
    uint64_t start = clock_gettime_nsec_np(CLOCK_MONOTONIC);
    CFUserNotificationRef dialog = CFUserNotificationCreate(NULL, 120,
        kCFUserNotificationNoteAlertLevel | CFUserNotificationSecureTextField(0),
        &error, (__bridge CFDictionaryRef)fields);
    if (!dialog) return NotReturned;
    if (!error) error = CFUserNotificationReceiveResponse(dialog, 120, &reply);
    if (error) CFUserNotificationCancel(dialog);
    uint64_t end = clock_gettime_nsec_np(CLOCK_MONOTONIC);
    bool present = active();
    CFStringRef answer = present && accepted(start,end,120,error,reply)
        ? CFUserNotificationGetResponseValue(dialog,kCFUserNotificationTextFieldValuesKey,0) : NULL;
    int status = receipt(start,end,error,reply,present,answer,word);
    CFRelease(dialog);
    return status;
}

static NSString *testWord(const char *bytes, size_t size) {
    if (size != 8) return nil;
    for (size_t i = 0; i < size; ++i)
        if (bytes[i] < 'A' || bytes[i] > 'Z' || bytes[i] == 'I' || bytes[i] == 'O') return nil;
    return [[NSString alloc] initWithBytes:bytes length:size encoding:NSASCIIStringEncoding];
}

static bool writeLabel(NSPasteboard *board, NSString *word) {
    NSString *line = [@"Orchard Clipboard: " stringByAppendingString:word];
    [board clearContents];
    return [board setString:line forType:NSPasteboardTypeString];
}

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        if (argc != 2 || strcmp(argv[1], "--return-word") || !getuid() || getuid() != geteuid()) return 77;
        char bytes[9] = {};
        size_t n = fread(bytes, 1, sizeof(bytes), stdin);
        NSString *word = testWord(bytes, n);
        if (!word || !feof(stdin) || ferror(stdin) || !active() || !approve() || !active()) return 77;
        if (!writeLabel(NSPasteboard.generalPasteboard, word)) return CopyFailed;
        return returned(word);
    }
}
