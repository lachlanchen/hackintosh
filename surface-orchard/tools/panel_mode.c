// Surface panel only. An app-scoped modeset preserves the logical desktop and refresh rate.
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int panel_mode(CGDisplayModeRef m, size_t pw, size_t ph) {
    return m && CGDisplayModeGetWidth(m) == 1620 && CGDisplayModeGetHeight(m) == 1080 &&
        CGDisplayModeGetPixelWidth(m) == pw && CGDisplayModeGetPixelHeight(m) == ph &&
        CGDisplayModeGetRefreshRate(m) == 60.0 && CGDisplayModeIsUsableForDesktopGUI(m);
}

static CGError apply(CGDirectDisplayID d, CGDisplayModeRef mode) {
    CGDisplayConfigRef config = NULL;
    CGError err = CGBeginDisplayConfiguration(&config);
    if (err) return err;
    err = CGConfigureDisplayWithDisplayMode(config, d, mode, NULL);
    if (err) {
        CGCancelDisplayConfiguration(config);
        return err;
    }
    return CGCompleteDisplayConfiguration(config, kCGConfigureForAppOnly);
}

static int matches(CGDirectDisplayID d, CGDisplayModeRef expected, size_t pw, size_t ph) {
    CGDisplayModeRef m = CGDisplayCopyDisplayMode(d);
    int ok = panel_mode(m, pw, ph) &&
        CGDisplayModeGetIODisplayModeID(m) == CGDisplayModeGetIODisplayModeID(expected);
    if (m) CGDisplayModeRelease(m);
    return ok;
}

int main(int argc, char **argv) {
    int cycle = argc == 2 && !strcmp(argv[1], "--cycle");
    if (!cycle && argc != 1) return 2;
    CGDirectDisplayID ids[2], d = CGMainDisplayID();
    uint32_t count = 0;
    if (CGGetOnlineDisplayList(2, ids, &count) || count != 1 || ids[0] != d ||
        !CGDisplayIsBuiltin(d) || !CGDisplayIsActive(d) || CGDisplayIsAsleep(d) ||
        CGDisplayIsInMirrorSet(d)) return 1;
    CGDisplayModeRef old = CGDisplayCopyDisplayMode(d), next = NULL;
    CFArrayRef modes = CGDisplayCopyAllDisplayModes(d, NULL);
    int result = 1;
    if (!modes || !panel_mode(old, 3240, 2160)) goto out;
    for (CFIndex i = 0; i < CFArrayGetCount(modes); ++i) {
        CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i);
        if (panel_mode(m, 1620, 1080) &&
            CGDisplayModeGetIODisplayModeID(m) != CGDisplayModeGetIODisplayModeID(old)) {
            if (next) goto out;
            next = m;
        }
    }
    if (!next) goto out;
    printf("Found internal 1x and 2x modes with identical logical size and refresh.\n");
    if (!cycle) { result = 0; goto out; }
    CGError err = apply(d, next);
    if (err) { fprintf(stderr, "Temporary modeset failed: %d\n", (int)err); goto out; }
    sleep(3);
    int applied = matches(d, next, 1620, 1080);
    err = apply(d, old);
    sleep(1);
    int restored = !err && matches(d, old, 3240, 2160);
    printf("Alternate mode observed: %d; original mode restored: %d\n", applied, restored);
    result = !(applied && restored);
out:
    if (modes) CFRelease(modes);
    if (old) CGDisplayModeRelease(old);
    return result;
}
