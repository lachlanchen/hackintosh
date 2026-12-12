#include "../trackpad/TypingGate.hpp"
#include <cassert>
int main() {
    for (unsigned i = 0; i < 256; ++i) {
        assert(TypingGate::keyboardReport(i) == (i == 1 || i == 2 || i == 3));
        assert(TypingGate::padReport(i) == (i == 4));
        assert(TypingGate::ordinaryKey(i) == (i >= 4 && i <= 223));
    }
    assert(TypingGate::matches(1118, 2338, true, 14, 4, 4, 7, 5));
    assert(!TypingGate::matches(1118, 2338, true, 14, 4, 4, 7, 4));
    assert(!TypingGate::matches(1118, 2338, true, 14, 4, 3, 7, 5));
    assert(!TypingGate::matches(1118, 2338, true, 10, 4, 4, 7, 5));
    assert(TypingGate::quietNs(400) == 400000000ULL);
    assert(TypingGate::quietNs(1000) == 1000000000ULL);
    assert(!TypingGate::quietNs(1001) && !TypingGate::quietNs(~0ULL));
    TypingGate gate;
    assert(gate.forward(true, 10, 400));
    gate.press(20);
    assert(gate.forward(true, 30, 400)); // existing drag
    assert(gate.forward(false, 40, 400));
    assert(!gate.forward(true, 50, 400));
    assert(!gate.forward(true, 900, 400)); // rejected palm has not lifted
    assert(gate.forward(false, 910, 400));
    assert(gate.forward(true, 920, 400)); // deliberate new gesture
    gate = {};
    gate.press(100);
    assert(gate.forward(true, 500, 400));
    gate = {};
    gate.press(500);
    gate.press(400);
    assert(!gate.forward(true, 899, 400));
    assert(gate.forward(false, 900, 400));
    assert(gate.forward(true, 900, 400));
    gate = {};
    gate.press(100);
    assert(gate.forward(true, 99, 400));
    assert(gate.forward(false, 100, 400));
    assert(gate.forward(true, 101, 0));
}
