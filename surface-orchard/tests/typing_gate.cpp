#include "../trackpad/TypingGate.hpp"
#include <cassert>
int main() {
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
}
