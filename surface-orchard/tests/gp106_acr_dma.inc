// SPDX-License-Identifier: MIT
// Included only after the whole-file and reference layout checks.
#include "../gpu/gp106/AcrMemory.hpp"

namespace {
using fixture::bus;
unsigned attempts=0, refused=0, lost=0;

struct Setup {
    IOMapper system{}, other{}, device{};
    IOService owner{};
    IOPCIDevice pci{};
    NoPort port;
    uint64_t epoch=9;
    frame::Reading sample{{9,21,0x136000a1,0x307},{9,22,0x136000a1,0x307}};
    frame::Grant grant{9,19,{0x100000000ULL,64*1024*1024},64,1,1,0};
    map::Reservation r{{9,20,0xe0000000,2},23,27,0x13570000};
    map::Memory memory{{pci,owner,device,{reinterpret_cast<uintptr_t>(&system)},epoch},port};
    IOReturn release=kIOReturnSuccess;
    Setup() {
        bus={};
        bus.scratchBytes=sizeof(map::Staging);
        IOMapper::gSystem=&system;
        pci.parent=&device;
        pci.client=&owner;
        owner.provider=&pci;
        pci.changeEpoch=&epoch;
    }
    ~Setup() {
        assert(memory.discard()==release);
        assert(memory.discard()==release && !memory.check(r));
        assert(!system.refs && !device.refs && !other.refs && !pci.bar.calls);
        for (const auto *m:{static_cast<fixture::Mapping *>(&bus),&bus.fifo,&bus.boot,&bus.scratch}) {
            assert(!m->bytes && !m->shadow && !m->allocations && !m->commands);
            assert(m->releases==m->detaches && m->releases<=1);
        }
        IOMapper::gSystem=nullptr;
    }
    void prepare(const Components &c,bool ok=true) {
        ++attempts;
        const auto rc=memory.prepare(r,sample,grant,c);
        assert((rc==kIOReturnSuccess)==ok);
        assert(memory.prepare(r,sample,grant,c)==kIOReturnBusy);
        if (!ok) {
            assert(!memory.check(r));
            ++refused;
        } else {
            assert(device.refs==1 && bus.boot.writes==1 && bus.boot.reads==1);
            assert(!bus.fifo.reads && !bus.fifo.writes);
        }
    }
    void reject(const map::Reservation &request) {
        assert(!memory.check(request) && !memory.check(r));
        ++lost;
    }
    void compare(const Components &c) {
        const auto *s=memory.check(r);
        assert(s && memory.check(r)==s && device.refs==1);
        const auto &layout=s->layout;
        Bootstrap reference{};
        orchard_hs_reference(c.loadBoot.p,c.load.p,0,layout.images.loadVA,layout.banks.shadowStart,
            reference.loadPages,reference.sec2Boot,reference.sec2Dmem,&reference.sec2Start);
        orchard_hs_reference(c.unloadBoot.p,c.unload.p,1,layout.images.unloadVA,layout.banks.shadowStart,
            reference.unloadPages,reference.pmuBoot,reference.pmuDmem,&reference.pmuStart);
        assert(!std::memcmp(&reference,&s->bootstrap,sizeof(reference)));
        for (unsigned i=0;i<6;++i) {
            const auto va=i==5 ? layout.images.unloadVA : layout.images.loadVA+i*pageBytes;
            const auto pte=little(s->mirror.tables+4*pageBytes+8*((va>>12)&511));
            const auto want=i==5 ? reference.unloadPages : reference.loadPages+i*pageBytes;
            assert(pte==(((bus.boot.first+8192*i)>>4)|0x6d));
            assert(!std::memcmp(bus.boot.deviceBytes()+i*pageBytes,want,pageBytes));
        }
    }
};

static void verifyDMA(const Components &c) {
    unsigned calls=0;
    for (unsigned n=0;n<16;++n) {
        Setup s;
        if (n&1) s.device.entry=12;
        if (n&2) s.pci.command=s.r.board.command=0x402;
        if (n&4) s.sample.first.sizeWord=s.sample.second.sizeWord=0x40000307;
        if (n&8) bus.boot.first=(uint64_t(1)<<47)-11*pageBytes;
        s.prepare(c);
        s.compare(c);
        calls=s.pci.checks;
    }
    assert(calls>10 && calls<100);
    for (unsigned k=1;k<=calls;++k) for (bool revoke : {true,false}) {
        Setup s;
        if (revoke) s.pci.changeAt=k;
        else s.pci.loseAt=k;
        ++attempts;
        if (s.memory.prepare(s.r,s.sample,s.grant,c)==kIOReturnSuccess) {
            if (s.memory.check(s.r)) assert(!s.memory.check(s.r));
            assert(!s.memory.check(s.r));
            ++lost;
        } else {
            assert(!s.memory.check(s.r));
            ++refused;
        }
        assert(s.pci.checks>=k);
    }
    for (unsigned f=0;f<34;++f) {
        Setup s;
        auto files=c;
        switch (f) {
        case 0: s.r.ticket=0; break;
        case 1: s.r.domain=0; break;
        case 2: ++s.r.board.previous; break;
        case 3: ++s.r.board.generation; break;
        case 4: s.r.tag=0; break;
        case 5: s.pci.parent=&s.other; break;
        case 6: s.pci.parent=nullptr; break;
        case 7: s.pci.command=6; break;
        case 8: s.pci.power=3; break;
        case 9: s.device.page=16384; break;
        case 10: s.device.dedicated=false; break;
        case 11: IOMapper::gSystem=&s.device; break;
        case 12: IOMapper::gSystem=nullptr; break;
        case 13: s.pci.client=nullptr; break;
        case 14: s.owner.provider=nullptr; break;
        case 15: bus.scratch.failReference=true; break;
        case 16: bus.boot.failBuffer=true; break;
        case 17: bus.boot.failCommand=true; break;
        case 18: bus.boot.failAttach=true; break;
        case 19: bus.boot.failPublish=true; break;
        case 20: bus.boot.failRead=1; break;
        case 21: bus.boot.buffered=true; break;
        case 22: --files.load.size; break;
        case 23: ++s.grant.extent.offset; break;
        case 24: bus.failReference=true; break;
        case 25: bus.fifo.failReference=true; break;
        case 26: bus.boot.first=bus.first; break;
        case 27: bus.boot.first=bus.fifo.first; break;
        case 28: bus.boot.first=1; break;
        case 29: bus.boot.first=uint64_t(1)<<47; break;
        case 30: bus.boot.first=0; break;
        case 31: bus.fifo.physical=bus.cpuPage(12); break;
        case 32: bus.buffered=true; break;
        case 33: bus.fifo.buffered=true; break;
        }
        s.prepare(files,false);
    }
    for (int n=0;n<6;++n) for (unsigned f=0;f<11;++f) {
        if (!n && (f==1 || f==2)) continue;
        Setup s;
        auto &b=bus.boot;
        switch (f) {
        case 0: b.badSegment=n; break;
        case 1: b.duplicateSegment=n; break;
        case 2: b.sameHost=n; break;
        case 3: b.shortPage=n; break;
        case 4: b.splitPage=n; break;
        case 5: b.badCpu=n; break;
        case 6: b.shiftSegment=n; break;
        case 7: b.physical=bus.cpuPage(0)-n*pageBytes; break;
        case 8: b.physical=bus.fifo.cpuPage(0)-n*pageBytes; break;
        case 9: b.changeRead=1; b.changeOffset=n*pageBytes; break;
        case 10: b.changeRead=1; b.changeOffset=(n+1)*pageBytes-1; break;
        }
        s.prepare(c,false);
        if (f<9) assert(!b.writes);
    }
    for (unsigned f=0;f<22;++f) {
        Setup s;
        s.prepare(c);
        auto r=s.r;
        switch (f) {
        case 0: ++r.ticket; break;
        case 1: ++r.domain; break;
        case 2: ++r.board.generation; break;
        case 3: ++r.board.previous; break;
        case 4: r.board.base^=0x1000000; break;
        case 5: r.board.command=0x402; break;
        case 6: ++r.tag; break;
        case 7: ++s.epoch; break;
        case 8: ++s.device.entry; break;
        case 9: s.device.active=false; break;
        case 10: s.pci.parent=&s.other; break;
        case 11: IOMapper::gSystem=&s.other; break;
        case 12: s.pci.command=0; break;
        case 13: s.pci.power=1; break;
        case 14: bus.boot.failRead=2; break;
        case 15: bus.boot.changeRead=2; bus.boot.changeOffset=6*pageBytes-1; break;
        case 16: s.pci.active=false; break;
        case 17: s.owner.active=false; break;
        case 18: s.pci.bar.shift=4096; break;
        case 19: s.pci.bar.extent-=1; break;
        case 20: bus.fifo.physical=bus.boot.cpuPage(5); break;
        case 21: s.pci.revision^=1; break;
        }
        s.reject(r);
    }
    for (unsigned kind=0;kind<3;++kind) {
        const auto pages=kind==0 ? 13 : kind==1 ? 1 : 6;
        for (int n=0;n<pages;++n) for (unsigned f=0;f<6;++f) {
            Setup s;
            s.prepare(c);
            auto &m=kind==0 ? static_cast<fixture::Mapping &>(bus) : kind==1 ? bus.fifo : bus.boot;
            switch (f) {
            case 0: m.movePage=n; break;
            case 1: m.shiftSegment=n; break;
            case 2: m.splitPage=n; break;
            case 3: m.badSegment=n; break;
            case 4: m.shortPage=n; break;
            case 5: m.badCpu=n; break;
            }
            s.reject(s.r);
        }
        for (unsigned f=1;f<=3;++f) {
            Setup s;
            s.prepare(c);
            auto &m=kind==0 ? static_cast<fixture::Mapping &>(bus) : kind==1 ? bus.fifo : bus.boot;
            m.failComplete=f&1;
            m.failDetach=f&2;
            s.release=m.failComplete ? kIOReturnNoResources : kIOReturnBusy;
        }
    }
    std::printf("ACR DMA: %u preparations, %u refusals, %u lost holds, %u ownership checkpoints. Host only.\n",
                attempts,refused,lost,calls);
}
}
