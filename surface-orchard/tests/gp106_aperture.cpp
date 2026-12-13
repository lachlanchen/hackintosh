#include "../gpu/gp106/Aperture.hpp"
#include <cassert>
#include <cstring>
#include <vector>

struct Fake {
    orchard::Config state{true, 0, 0};
    bool open = true, map = true, ignoreEnable = false, ignoreRestore = false, raced = false;
    bool removedAfterRead = false;
    unsigned reads = 0, opens = 0;
    std::vector<bool> writes;
    orchard::Config sample() { return state; }
    bool openExclusive() { ++opens; return open; }
    bool mapBAR0Page() { return map; }
    bool memoryEnable(bool on) {
        writes.push_back(on);
        bool prior = state.command & 2;
        if (on && !ignoreEnable) state.command |= 2;
        if (!on && !ignoreRestore) state.command &= ~2;
        return raced || prior;
    }
    uint32_t readBoot0() {
        assert(open && map && state.power == 0 && (state.command & 2));
        ++reads;
        if (removedAfterRead) state.card = false;
        return 0x136000a1;
    }
};
int main() {
    auto test = [](Fake &d, const char *state, std::vector<bool> writes, unsigned reads) {
        orchard::Evidence e;
        assert(!std::strcmp(orchard::identify(d, e), state));
        assert(d.writes == writes && d.reads == reads && e.read == (reads == 1));
        return e;
    };
    for (unsigned cmd : {0u, 0x400u}) {
        Fake d; d.state.command = cmd;
        auto e = test(d, "GP106-identified", {true,false}, 1);
        assert(e.changed && e.restored && d.state.command == cmd);
    }
    Fake enabled; enabled.state.command = 2; test(enabled, "GP106-identified", {}, 1);
    for (unsigned cmd:{2u,4u,6u,0x402u,0x406u}) {
        Fake d;
        d.state.command=cmd;
        orchard::Evidence e;
        assert(!std::strcmp(orchard::identify(d,e,true),"not-quiescent"));
        assert(!d.opens && !d.reads && d.writes.empty());
    }
    Fake active; active.state.command = 4; test(active, "not-quiescent", {}, 0);
    for (int power : {-1,1,2,3}) {
        Fake d; d.state.power = power;
        test(d, power < 0 ? "power-capability-unavailable" : "not-in-D0", {}, 0);
        assert(!d.opens);
    }
    Fake absent; absent.state.card = false; test(absent, "pci-config-unavailable", {}, 0);
    Fake allOnes; allOnes.state.command = 0xffff; test(allOnes, "pci-config-unavailable", {}, 0);
    Fake busy; busy.open = false; test(busy, "provider-busy", {}, 0);
    Fake noPage; noPage.map = false; test(noPage, "BAR0-not-confirmed", {}, 0);
    Fake ignored; ignored.ignoreEnable = true; test(ignored, "decode-not-confirmed", {true}, 0);
    Fake race; race.raced = true; test(race, "decode-already-acquired-elsewhere", {true}, 0);
    Fake failed; failed.ignoreRestore = true; test(failed, "restore-not-confirmed", {true,false}, 1);
    Fake removed; removed.removedAfterRead = true; test(removed, "restore-not-confirmed", {true}, 1);
}
