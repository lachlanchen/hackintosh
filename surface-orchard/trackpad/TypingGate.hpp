// SPDX-License-Identifier: GPL-2.0
#pragma once

// One instance per Type Cover. No keys, coordinates or reports are retained.
struct TypingGate {
    unsigned long long lastPress = 0;
    bool held = false, suppressed = false;
    void press(unsigned long long now) { lastPress = now; }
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
