#include "../gpu/gp106/Identity.hpp"
#include <cassert>
#include <initializer_list>

int main() {
    using namespace orchard;
    assert(endpoint(0x1c2010de, 0x00241414, 0x030200a1, 2, 0, 0));
    assert(!endpoint(0x1c2010de, 0x00241414, 0x030200a1, 0, 0, 0));
    assert(!endpoint(0x1c2010de, 0x00251414, 0x030200a1, 2, 0, 0));
    assert(!endpoint(0x1c2010de, 0x00241414, 0x030000a1, 2, 0, 0));
    assert(!endpoint(0xffffffff, 0xffffffff, 0xffffffff, 2, 0, 0));
    assert(reachable(2, 0x60, 0));
    assert(!reachable(4, 0x60, 0));
    assert(!reachable(0xffff, 0x60, 0));
    for (int d = 1; d < 4; ++d) assert(!reachable(2, 0x60, d));
    for (unsigned cap : {0u, 0x20u, 0x41u, 0xfcu}) assert(!reachable(2, cap, 0));
    assert(gp106(0x136000a1) && !gp106(0x134000a1));
    assert(!gp106(0xffffffff) && !gp106(0));
}
