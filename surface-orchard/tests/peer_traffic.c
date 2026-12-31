#define main peer_main
#include "../tools/peer_traffic.c"
#undef main
#include <assert.h>

int main(void) {
    assert(peer_name("awdl0") && peer_name("awdl2147483647"));
    const char *bad[] = {"", "en5", "lo0", "awdl", "awdl00", "awdl-1", "awdl2147483648",
                         "awdl9999999999999999", "awdl0 "};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) assert(!peer_name(bad[i]));
    uint64_t tx, rx;
    // Exercise the actual BSD ABI without opening a socket or generating any traffic.
    unsigned index = counters("lo0", &tx, &rx);
    assert(index && index == if_nametoindex("lo0"));
    assert(!counters("no-such-port", &tx, &rx));
    char *args[] = {"traffic", "lo0"};
    assert(peer_main(2, args) == 77); // Loopback is not admitted by the shipping helper.
    return 0;
}
