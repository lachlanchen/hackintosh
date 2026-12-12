// SPDX-License-Identifier: GPL-2.0
#pragma once

// One instance per Type Cover. No keys, coordinates or reports are retained.
struct TypingGate {
    static bool matches(unsigned long long vendor, unsigned long long product, bool usb,
                        unsigned keys, unsigned pads, unsigned button,
                        unsigned mode, unsigned transducers) {
        return usb && vendor == 0x045e && product == 0x0922 &&
               keys == 0x0e && pads == 4 && button == 4 && mode == 7 && transducers == 5;
    }
    static bool keyboardReport(unsigned id) { return id >= 1 && id <= 3; }
    static bool padReport(unsigned id) { return id == 4; }
    static bool ordinaryKey(unsigned usage) { return usage >= 4 && usage < 0xe0; }
    static unsigned long long quietNs(unsigned long long ms) {
        return ms <= 1000 ? ms * 1000000ULL : 0;
    }

    unsigned long long lastPress = 0;
    bool held = false, suppressed = false;
    void press(unsigned long long now) {
        if (now > lastPress) lastPress = now;
    }
    bool forward(bool active, unsigned long long now, unsigned long long quiet) {
        if (!active) {
            held = suppressed = false;
            return true; // Always deliver button-up and all-fingers-up.
        }
        if (!held) {
            suppressed = lastPress && now >= lastPress && now-lastPress < quiet;
            held = true;
        }
        return !suppressed;
    }
};
