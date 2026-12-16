// SPDX-License-Identifier: MIT
#include "radio_mapper_fixture.hpp"
#include "../radio/mapper/RadioMapper.hpp"
#include "../radio/mapper/StationDomain.hpp"
#include <atomic>
#include <cstdio>
#include <initializer_list>
#include <thread>

using orchard::radio::qualify;
using orchard::radio::Result;
using simulated::io;

namespace {
struct Hardware {
    IOService client;
    IOService competitor;
    IOMapper system,mapper;
    IOPCIDevice pci;
    Hardware() {
        IOMapper::gSystem=&system;
        pci.number=2;
        mapper.number=3;
        pci.client=&client;
        pci.parent=&mapper;
        client.provider=&pci;
        pci.nextClient=&competitor;
        io={&mapper};
    }
    ~Hardware() {
        IOMapper::gSystem=nullptr;
        assert(!io.allocations && !io.mappings && !io.prepared);
        assert(io.completions==io.clears && io.clears<=1);
    }
    void test(Result expected) {
        assert(qualify(pci,client,pci.epoch)==expected);
        assert(!mapper.refs && !system.refs);
        if (expected==Result::passed)
            assert(io.completions==1 && io.syncs==10 && io.ranges==11);
    }
    void closed(Result expected,unsigned opens,unsigned closes) {
        pci.selected=pci.parent;
        pci.parent=nullptr;
        pci.client=nullptr;
        const auto result=orchard::radio::qualifyClosed(pci,client,pci.epoch);
        if (result!=expected)
            std::fprintf(stderr,"open=%u close=%u epoch-step=%u replace=%u got %d expected %d\n",
                         pci.onOpen,pci.onClose,pci.change,pci.replace,int(result),int(expected));
        assert(result==expected);
        assert(pci.opens==opens && pci.closes==closes);
        assert(!mapper.refs && !system.refs && !io.allocations && !io.mappings);
    }
};

void testStation() {
    using orchard::radio::StationDomain;
#ifdef ORCHARD_DOMAIN_LEASE
    for (unsigned change=0;change<3;++change) {
        Hardware h;
        IOMapper replacement;
        replacement.number=h.mapper.number=0;
        io.retained=true;
        StationDomain d;
        assert(d.bind(h.pci,h.client) && d.current() && h.mapper.refs==1);
        if (change==1) h.pci.parent=&replacement;
        if (change==2) ++h.mapper.number;
        assert(d.current()==!change);
        d.detach();
        assert(!h.mapper.refs && !replacement.refs);
    }
    {
        Hardware h;
        h.mapper.number=0;
        h.closed(Result::passed,1,1);
    }
#endif
    for (unsigned initial:{0u, 2u, 0x400u, 0x402u}) {
        Hardware h;
        io.retained=true;
        h.pci.command=initial;
        StationDomain d;
        assert(d.bind(h.pci,h.client) && d.decode() && d.arm() && d.quiesce());
        d.detach();
        assert(h.pci.command==initial && h.pci.memoryWrites==((initial&2) ? 0u : 2u));
        assert(h.pci.enable==1 && h.pci.disable==1 && !d.quarantined());
    }
    for (unsigned event=0; event<16; ++event) {
        Hardware h;
        io.retained=true;
        StationDomain d;
        assert(d.bind(h.pci,h.client) && h.mapper.refs==1 && !h.pci.enable && !h.pci.disable);
        assert(!d.bind(h.pci,h.client));
        assert(!d.command(0) && !d.command(32769));
        for (unsigned bytes:{1u,256u,2560u,3072u,4096u,4097u,32768u}) {
            io.commandBytes=bytes;
            auto *cmd=d.command(bytes);
            assert(cmd);
            cmd->release();
        }
        h.pci.command=0x402;
        switch (event) {
        case 0: assert(d.arm() && d.decoded(true));
                assert(d.quiesce() && d.decoded(false) && !d.quarantined()); break;
        case 1: h.pci.parent=&h.system; break;
        case 2: h.pci.client=&h.competitor; break;
        case 3: ++h.mapper.number; break;
        case 4: h.mapper.page=8192; break;
        case 5: h.client.active=false; break;
        case 6: h.client.requested=false; break;
        case 7: ++h.pci.number; break;
        case 8: d.invalidate(); break;
        case 9: IOMapper::gSystem=nullptr; break;
        case 10: io.loseDuringCreation=&h.pci; break;
        case 11: assert(d.arm()); h.pci.stuck=true;
                 assert(!d.quiesce() && d.quarantined()); break;
        case 12: h.pci.stuck=true; assert(!d.arm() && !d.live()); break;
        case 13: h.pci.power=3; break;
        case 14: h.pci.command=6; break;
        case 15: h.pci.vendor=0; break;
        }
        if (event && event<=12) assert(!d.command(io.commandBytes) && !d.live());
        if (event) assert(!d.arm());
        if (event!=0 && event!=11 && event!=12) assert(!h.pci.enable && !h.pci.disable);
        d.detach();
        assert(!h.mapper.refs && !d.current() && !d.bind(h.pci,h.client));
    }
    std::puts("8897 station: retained mapper, seven lengths, invalidation, master readback and quarantine. Host only.");
}

void testSession() {
    using orchard::radio::qualifyClosed;
    unsigned total=0;
    {
        orchard::radio::OneShot gate;
        std::atomic<unsigned> accepted{0};
        std::thread threads[16];
        for (auto &t:threads)
            t=std::thread([&] { if (gate.take()) ++accepted; });
        for (auto &t:threads) t.join();
        assert(accepted==1 && !gate.take());
    }
    {
        Hardware h;
        assert(qualifyClosed(h.pci,h.client,h.pci.epoch)==Result::busy);
        h.pci.client=nullptr;
        assert(qualifyClosed(h.pci,h.client,h.pci.epoch)==Result::mapper);
        assert(!h.mapper.refs && !h.pci.opens && !h.pci.closes);
    }
    {
        Hardware h;
        h.pci.command=4;
        h.closed(Result::refused,0,0);
    }
    {
        Hardware h;
        h.pci.parent=nullptr;
        h.closed(Result::refused,1,1);
    }
    for (unsigned cmd:{0u,2u,0x400u,0x402u}) {
        Hardware h;
        h.pci.command=cmd;
        h.closed(Result::passed,1,1);
        assert(h.pci.command==cmd && !h.pci.client && io.syncs==10 && io.completions==1);
        total=h.pci.copies;
    }
    assert(total==25);
    for (unsigned n=1;n<=7;++n) {
        Hardware h;
        h.pci.onOpen=n;
        // Persistent changes also prevent post-close confirmation.
        h.closed(n==1 ? Result::open : Result::close,1,n!=1 && n!=4);
        assert(!io.syncs);
    }
    for (unsigned n=1;n<=5;++n) {
        Hardware h;
        h.pci.onClose=n;
        h.closed(Result::close,1,1);
        assert(io.completions==1);
    }
    for (unsigned i=1;i<=total;++i) {
        Hardware h;
        h.pci.change=i;
        h.closed(i==1 ? Result::changed : Result::close,i!=1,i!=1);
        Hardware other;
        other.pci.replace=i;
        other.closed(i==1 ? Result::changed : Result::close,i!=1,0);
        assert(other.pci.client==&other.competitor);
    }
    std::puts("8897 isolated client: one of 16 requests, 4 commands, 12 open/close faults, 50 interruptions. Host only.");
}
}

int main() {
    testStation();
    unsigned observations;
    {
        Hardware h;
        h.test(Result::passed);
        observations=h.pci.copies;
        assert(observations==24);
    }
    for (unsigned f=0;f<26;++f) {
        Hardware h;
        switch (f) {
        case 0: h.pci.bus=2; break;
        case 1: h.pci.slot=1; break;
        case 2: h.pci.fn=1; break;
        case 3: h.pci.vendor^=1; break;
        case 4: h.pci.subsystem^=1; break;
        case 5: ++h.pci.revision; break;
        case 6: h.pci.pm=false; break;
        case 7: h.pci.capability=0; break;
        case 8: h.pci.capability=0x41; break;
        case 9: h.pci.capability=0xfc; break;
        case 10: h.pci.power=3; break;
        case 11: h.pci.command=6; break;
        case 12: h.pci.client=nullptr; break;
        case 13: h.client.provider=nullptr; break;
        case 14: h.client.active=false; break;
        case 15: h.client.requested=false; break;
        case 16: h.pci.active=false; break;
        case 17: h.pci.parent=&h.client; break;
        case 18: h.pci.parent=&h.system; break;
        case 19: h.mapper.active=false; break;
        case 20: h.mapper.dedicated=false; break;
        case 21: h.mapper.page=16384; break;
        case 22: h.pci.epoch=0; break;
        case 23: h.mapper.number=h.pci.number; break;
        case 24: IOMapper::gSystem=nullptr; break;
        case 25: IOMapper::gSystem=reinterpret_cast<IOMapper *>(1); break;
        }
        h.test(Result::refused);
        assert(!io.ranges && !io.syncs);
    }
    for (unsigned i=1;i<=observations;++i) {
        for (unsigned loss=0;loss<2;++loss) {
            Hardware h;
            (loss ? h.pci.lose : h.pci.change)=i;
            h.test(i<=2 ? Result::refused : Result::changed);
        }
    }
    for (unsigned n=1;n<=15;++n) {
        Hardware h;
        io.fault=n;
        h.test(n<=3 ? Result::allocation : n<=5 ? Result::preparation :
               n<=11 ? Result::address : n==12 ? Result::changed :
               n==13 ? Result::synchronization : Result::release);
        assert(io.completions==(n>5));
    }
    std::puts("8897 IOKit stand-in: explicit mapper, 26 owner refusals, 48 binding faults, 15 DMA faults. No hardware.");
    testSession();
}
