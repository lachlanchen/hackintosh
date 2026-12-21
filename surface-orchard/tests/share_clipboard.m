// SPDX-License-Identifier: GPL-2.0-only
#define main unusedClipboardMain
#import "../tools/share_clipboard.m"
#undef main
#include <assert.h>

int main(void) {
    @autoreleasepool {
        assert(!testWord("ABCDEFG", 7));
        assert(!testWord("ABCDEFGHJ", 9));
        assert(!testWord("ABCDEFG-", 8));
        assert(!testWord("ABCDIFGH", 8));
        assert(!testWord("ABCDOFGH", 8));
        assert(!testWord("ABCDEFGh", 8));
        NSString *word = testWord("ABCDEFGH", 8);
        assert([word isEqualToString:@"ABCDEFGH"]);
        assert(!accepted(1, 2, 45, 0, kCFUserNotificationDefaultResponse));
        assert(!accepted(1, 2, 45, 0, kCFUserNotificationCancelResponse));
        assert(!accepted(1, 2, 45, 1, kCFUserNotificationAlternateResponse));
        assert(!accepted(1, 45000000001ULL, 45, 0, kCFUserNotificationAlternateResponse));
        assert(accepted(1, 2, 45, 0, kCFUserNotificationAlternateResponse));
        NSPasteboard *scratch = [NSPasteboard pasteboardWithUniqueName];
        assert(scratch && ![scratch.name isEqualToString:NSPasteboardNameGeneral]);
        @try {
            assert(writeLabel(scratch, word));
            NSString *text = [scratch stringForType:NSPasteboardTypeString];
            assert([text isEqualToString:@"Orchard Clipboard: ABCDEFGH"]);
            assert(!matches((__bridge CFStringRef)text, word));
            assert(!matches(NULL, word));
            assert(!matches(CFSTR("ABCDEFGJ"), word));
            assert(matches(CFSTR("ABCDEFGH"), word));
        } @finally {
            [scratch releaseGlobally];
        }
    }
    return 0;
}
