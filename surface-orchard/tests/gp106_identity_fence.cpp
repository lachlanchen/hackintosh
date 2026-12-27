// SPDX-License-Identifier: MIT
#include "gp106_probe_fixture.hpp"
#include "../gpu/gp106/IdentityFence.hpp"
#include <cstdio>
#include <initializer_list>

namespace {
using orchard::PowerDrain;
enum class Change { deferred, expired, removed, closed, retired };
struct Trial {
    IOPCIDevice pci;
    IOService owner;
    PowerDrain drain;
    unsigned stop=0,steps=0,enabled=0,read=0,restored=0;
    Change change=Change::deferred;
    uint64_t clock=100;
    static inline Trial *active;
    static uint64_t now() { return active->clock; }
    static void step() {
        auto &t=*active;
        // Only a timely pending power transition permits any more PCI
        // calls, and only if entry actually changed the command first.
        if (t.stop && t.steps>=t.stop)
            assert(t.change==Change::deferred && t.enabled && t.drain.restoring(now));
        if (++t.steps!=t.stop) return;
        switch (t.change) {
        case Change::removed: t.pci.active=false; break;
        case Change::closed: t.owner.provider=nullptr; break;
        case Change::retired: t.drain.retire(); break;
        default:
            assert(t.drain.will(now())==PowerDrain::waitUs);
            if (t.change==Change::expired) t.clock+=PowerDrain::sendNs;
        }
    }
    Trial() {
        active=this;
        owner.provider=&pci;
        pci.onAccess=step;
        pci.command=0x400;
        assert(drain.enter());
    }
};

struct Adapter {
    IOPCIDevice *pci;
    IOService *client;
    const char *detail=nullptr;
    bool opened=false;
    Adapter(IOPCIDevice *p,IOService *o):pci(p),client(o) {}
    bool owned() const { return opened && pci->isOpen(client); }
    bool openExclusive() {
        assert(!opened && !pci->client);
        opened=true;
        pci->client=client;
        Trial::step();
        return true;
    }
    IODeviceMemory *descriptor() const { return pci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0); }
    uint32_t registerValue() const { return pci->configRead32(kIOPCIConfigBaseAddress0); }
    template<class Object> bool matches(Object *o,uint32_t base,unsigned expected) const {
        IOByteCount length=0;
        return o->getPhysicalSegment(0,&length,kIOMemoryMapperNone)==base && length==expected;
    }
    IOMemoryMap *firstPage(IODeviceMemory *bar) {
        auto *page=&bar->pages[0];
        page->acquired=true;
        page->physical=bar->base;
        Trial::step();
        return page;
    }
    bool readOnly(IOMemoryMap *page) const {
        return page->options==(kIOMapReadOnly|kIOMapInhibitCache);
    }
    bool memoryEnable(bool on) {
        auto &t=*Trial::active;
        assert(owned() && (on ? t.drain.running() : t.drain.restoring(Trial::now)));
        assert(pci->command==(on ? 0x400u : 0x402u));
        pci->command^=2;
        (on ? t.enabled : t.restored)=t.steps+1;
        Trial::step();
        return !on;
    }
    uint32_t readBoot0() {
        auto &t=*Trial::active;
        assert(owned() && t.drain.running() && pci->command==0x402 && !t.read);
        t.read=t.steps+1;
        Trial::step();
        return 0x136000a1;
    }
};

unsigned run(unsigned stop,Change change) {
    Trial t;
    t.change=change;
    t.stop=stop;
    orchard::IdentityFence<Adapter> card(&t.pci,&t.owner,t.drain,Trial::now);
    orchard::Evidence evidence;
    const auto result=orchard::identify(card,evidence,t.drain,true);
    assert(!std::strcmp(result,"GP106-identified")==!stop);
    assert(evidence.read==bool(t.read) && evidence.changed==bool(t.enabled));
    if (!stop) assert(evidence.read && evidence.restored && t.restored);
    else {
        assert(t.steps>=stop && t.enabled<=stop && t.read<=stop);
        if (change==Change::deferred && t.enabled) assert(t.restored && evidence.restored);
        else assert(t.steps==stop && t.restored<=stop);
    }
    return t.steps;
}
}

int main() {
    const auto calls=run(0,Change::deferred);
    for (unsigned at=1;at<=calls;++at) {
        for (auto fault:{Change::deferred,Change::expired,Change::removed,Change::closed,Change::retired})
            run(at,fault);
    }
    std::printf("GTX identity: %u interrupted operations. Only owned timely undo; no resumed observation.\n",calls*5);
}
