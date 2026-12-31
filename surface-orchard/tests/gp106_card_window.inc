// SPDX-License-Identifier: MIT
// The production mapping code sees the IOKit fixture, not prebuilt Views.
// Keep hardware responses in the existing independent RAM model.
#include "../gpu/gp106/CardWindow.hpp"
#ifdef ORCHARD_RECORD_WINDOW
#include <sys/mman.h>
namespace orchard::pascal::frame::acr {
struct RecordFixture {
    static bool aperture(const CardOwner &owner) {
        return owner.range(0,CardOwner::count);
    }
    template<class Verify> static void observe(const CardOwner &owner,Verify verify) {
        const auto &s=owner.store_;
        if (s.pass!=CardOwner::Pass::binding) return;
        auto grant=owner.pins_.grant;
        grant.extent.bytes-=sizeof(Mirror);
        verify(initial::Input{*s.arena,grant,*s.channel,s.binding});
    }
};
}
#endif
namespace windowtest {
namespace mapped {
#ifdef ORCHARD_INSTANCE_WINDOW
#include "gp106_instance_window.inc"
#endif
constexpr unsigned count=32;
static_assert(count==ContextViews::count+10);
struct Card final : CardOwner {
    Host &host;
    bool active=true,stopped=false;
    mutable unsigned allow=0;
    unsigned deny=0;
#ifdef ORCHARD_RECORD_WINDOW
    bool checkedRoot=false;
#endif
    Card(const CardPins &p,Host &h) : CardOwner(p),host(h) {}
    bool leased(const CardPins &) const override { return active; }
    bool admits(const volatile void *,size_t) const override {
        return ++allow!=deny;
    }
    bool quiesced(const CardPins &) const override { return stopped; }
    bool authorize(Unit u,const Attempt &a,const Layout &l,const Bootstrap &i) override {
        Views dummy{};
        Controllers r{};
        assert(controllers(table(36),table(37),r));
        return host.acquire(r,u,a,l,i,dummy);
    }
    bool observe(const Hold &h,const Lease *l,Stamp &out) override {
        if (!host.held(h,l,out)) return false;
#ifdef ORCHARD_INSTANCE_WINDOW
        if (ram.active) ram.tick(host,out);
#endif
#ifdef ORCHARD_RECORD_WINDOW
        if (ram.active && !checkedRoot) RecordFixture::observe(*this,[&](const init::Input &in) {
            ContextViews v{};
            assert(host.bound(h,in,v));
            ram.checkRoot(in);
            checkedRoot=true;
        });
#endif
        return true;
    }
    bool events(const Hold &h) override { return host.events(h); }
#ifndef ORCHARD_INSTANCE_WINDOW
    bool install(const Hold &h,const init::Input &in,InstanceViews &v) override {
        return host.install(h,in,v);
    }
    bool generate(const Hold &h,const init::Input &in,graph::fecs::Binding &b) override {
        return host.generate(h,in,b);
    }
    bool saved(const Hold &h,const init::Input &in,SavedViews &v) override {
        return host.saved(h,in,v);
    }
#endif
#ifndef ORCHARD_RECORD_WINDOW
    bool records(const Hold &h,const init::Input &in,ContextRecords &o) override {
        ContextViews v{};
        if (!host.bound(h,in,v)) return false;
#ifdef ORCHARD_INSTANCE_WINDOW
        ram.checkRoot(in);
        o={v.first,v.second,v.tables,v.plan};
#else
        o={v.first,v.second,v.tables,v.plan,v.header};
#endif
        return true;
    }
#endif
    bool synchronize(const Hold &h,frame::Grant g,const UploadViews &v,UploadSync a) override {
        return host.synchronize(h,g,v,a);
    }
    void isolate(const Hold &h,frame::Grant g) override { host.isolate(h,g); }
    bool resetConfirmed(const Hold &h,frame::Grant g) const override { return host.resetConfirmed(h,g); }
};

struct Platform {
    IOService client;
    IOPCIDevice pci;
    orchard::DomainLease<IOMapper> domain;
    uint64_t epoch=1;
#ifdef ORCHARD_RECORD_WINDOW
    Snapshot first=table(36),second=table(37);
#endif
    explicit Platform(FirmwarePin &pin) {
        client.provider=&pci;
        pci.client=&client;
        pci.command=0x406;
        pci.parent=&pin.mapper;
        assert(domain.acquire(pin.mapper));
    }
    ~Platform() {
        for (auto &m:pci.bar.pages)
            assert(!m.duplicate && m.unmapped==m.acquired && m.released==m.unmapped);
        domain.retire();
    }
    CardPins prepare(FirmwarePin &pin,Host &host,const Layout &layout,const Bootstrap &b) {
        Controllers r{};
        assert(controllers(table(36),table(37),r));
        auto &mem=pci.bar;
        unsigned index=0;
        auto add=[&](uint32_t offset,uint32_t *address,bool readOnly=false,unsigned bytes=4096) {
            assert(index<count && address && !(uintptr_t(address)%4096));
            const unsigned bits=kIOMapInhibitCache|(readOnly?kIOMapReadOnly:0);
            mem.expected[index]={offset,bytes,bits};
            auto &m=mem.pages[index++];
            m.alias=uintptr_t(address);
            m.options=bits;
            m.extent=m.bytes=bytes;
        };
        resetPages();
        reg(0)=0x136000a1;
        for (unsigned i=0;i<ContextViews::count;++i) add(ContextViews::offsets[i],bar[i],!i);
        add(0x87000,host.sec);
        add(0x100000,host.fb);
        add(0x10a000,host.power);
        add(0x409000,host.fe);
        add(0x41a000,host.gp);
        add(0x1000,ap.control);
        add(0x800000,ap.slot);
        add(0x70000,ap.cache);
        add(0x3000,ap.dma,true);
        add(0x700000,ap.window,false,1u<<20);
        assert(index==count);
        return {{pci,client,pin.mapper,{uintptr_t(&pin.system)},epoch},mem,domain,mem.base,0x406,
                {1,5,{high,64*1024*1024},64,1,1,0},backing,pin.view,r,layout,b
#ifdef ORCHARD_RECORD_WINDOW
                ,&first,&second,tables
#endif
        };
    }
};

static void refusals(FirmwarePin &pin,Host &host,const Layout &layout,const Bootstrap &image) {
    unsigned refused=0;
#ifdef ORCHARD_RECORD_WINDOW
    for (unsigned f=0;f<12;++f) {
        auto hw=std::make_unique<Platform>(pin);
        auto p=hw->prepare(pin,host,layout,image);
        prog::Tables &t=p.tables;
        uint8_t *bad=nullptr;
        switch (f) {
        case 0: p.first=nullptr; break;
        case 1: p.second=p.first; break;
        case 2: ++hw->first.ordinal; break;
        case 3: ++hw->second.runMask[0]; break;
        case 4: --t.noncontext.size; break;
        case 5: t.context.p=t.noncontext.p; break;
        case 6: bad=tableData; break;
        case 7: bad=tableData+312*8; break;
        case 8: bad=tableData+312*8+518*12; break;
        case 9: bad=tableData+sizeof(tableData)-1; break;
        case 10: t.methods.p=reinterpret_cast<const uint8_t *>(UINTPTR_MAX-64); break;
        case 11: ++p.controllers.ordinal; break;
        }
        if (bad) *bad^=1;
        Card owner(p,host);
        assert(!owner.open() && owner.state()==Card::State::closed &&
               !hw->pci.bar.calls && !owner.open() && !owner.close());
        if (bad) *bad^=1;
    }
    puts("Pinned graphics records: 12 rejected inputs before any register mapping.");
    for (unsigned f=0;f<8;++f) {
        auto hw=std::make_unique<Platform>(pin);
        Card owner(hw->prepare(pin,host,layout,image),host);
        assert(owner.open() && RecordFixture::aperture(owner));
        switch (f) {
        case 0: hw->pci.power=3; break;
        case 1: hw->pci.power=0xffff; break;
        case 2: hw->pci.command&=~2; break;
        case 3: hw->pci.command&=~4; break;
        case 4: hw->pci.client=nullptr; break;
        case 5: hw->pci.decodedBase+=0x1000000; break;
        case 6: hw->pci.capabilityID=0xff; break;
        case 7: hw->client.provider=nullptr; break;
        }
        assert(!mprotect(bar[0],4096,PROT_NONE));
        // A stale mapping is still valid to IOKit. Touching the BAR
        // before checking the PCI transition would fault in this fixture.
        assert(!RecordFixture::aperture(owner));
        assert(!mprotect(bar[0],4096,PROT_READ|PROT_WRITE));
        assert(!owner.close() && !hw->pci.bar.pages[0].unmapped);
        owner.stopped=true;
        assert(owner.close());
    }
    puts("Pinned graphics records: eight stale PCI leases rejected without touching BAR0.");
#endif
    for (unsigned n=0;n<count;++n) for (unsigned f=0;f<12;++f) {
        auto hw=std::make_unique<Platform>(pin);
        Card owner(hw->prepare(pin,host,layout,image),host);
        auto &mem=hw->pci.bar;
        auto &m=mem.pages[n];
        switch (f) {
        case 0: mem.fail=n+1; break;
        case 1: m.task=0; break;
        case 2: m.options^=kIOMapReadOnly; break;
        case 3: m.options^=kIOMapInhibitCache; break;
        case 4: m.alias+=4; break;
        case 5: --m.bytes; break;
        case 6: --m.extent; break;
        case 7: m.shift=4096; break;
        case 8: if (!n) reg(0)=0; else m.alias=mem.pages[0].alias; break;
        case 9: if (!n) ++reg(0); else mem.repeat=n+1; break;
        case 10: owner.deny=n+1; break;
        case 11: m.fail=true; owner.deny=n+1; break;
        }
        assert(!owner.open() && mem.calls==n+1 && !owner.open() && !owner.close());
        assert(owner.state()==(m.fail ? Card::State::unmapFailed : Card::State::closed));
        ++refused;
    }
    for (unsigned f=0;f<18;++f) {
        auto hw=std::make_unique<Platform>(pin);
        auto p=hw->prepare(pin,host,layout,image);
        switch (f) {
        case 0: ++p.grant.generation; break;
        case 1: p.grant.channel=p.grant.channels; break;
        case 2: p.grant.extent.bytes-=4096; break;
        case 3: p.boot.mapper=&pin.other; break;
        case 4: p.controllers.sec2.interrupt=0; break;
        case 5: hw->pci.power=3; break;
        case 6: hw->pci.command=2; break;
        case 7: hw->pci.parent=&pin.other; break;
        case 8: hw->client.provider=nullptr; break;
        case 9: hw->pci.client=nullptr; break;
        case 10: ++hw->pci.revision; break;
        case 11: ++hw->pci.bar.shift; break;
        case 12: hw->domain.retire(); break;
        case 13: hw->pci.changeEpoch=&hw->epoch; hw->pci.changeAt=6; break;
        case 14: hw->pci.loseAt=10; break;
        case 15: ++p.layout.instance.offset; break;
        case 16: ++p.layout.tables.bytes; break;
        case 17: hw->pci.active=false; break;
        }
        Card owner(p,host);
        assert(!owner.open() && owner.state()==Card::State::closed && !owner.open());
        ++refused;
    }
    for (unsigned f=0;f<10;++f) {
        auto hw=std::make_unique<Platform>(pin);
        Card owner(hw->prepare(pin,host,layout,image),host);
        QueueOwner &queue=owner;
        BootMapping result{};
        assert(owner.open() && !owner.open() && !owner.close());
        Backing b=backing;
        switch (f) {
        case 0: ++hw->epoch; break;
        case 1: hw->pci.active=false; break;
        case 2: IOMapper::gSystem=&pin.other; break;
        case 3: owner.active=false; break;
        case 4: b.load[3]+=4096; break;
        case 5: ++b.domain; break;
        case 6: hw->domain.retire(); break;
        case 7: hw->pci.parent=&pin.other; break;
        case 8: hw->pci.parent=nullptr; break;
        case 9: hw->pci.changeAt=hw->pci.checks+1; hw->pci.changeEpoch=&hw->epoch; break;
        }
        assert(!queue.mapping(b,result) && !result.mapper && owner.state()==Card::State::invalid);
        IOMapper::gSystem=&pin.system;
        hw->pci.parent=&pin.mapper;
        hw->pci.active=owner.active=true;
        hw->epoch=1;
        assert(!queue.mapping(backing,result) && !owner.close() && !hw->pci.bar.pages[0].unmapped);
        owner.stopped=true;
        assert(owner.close() && !owner.close());
        ++refused;
    }
    std::printf("Card mappings: %u refusals across %u pinned views and the board lifetime. RAM only.\n",refused,count);
}

static void aliases(const Components &c) {
    const auto start=uint64_t{0xe0000000};
    const auto end=start+0x1000000;
    for (unsigned page=0;page<20;++page) {
        Trial<> t(c);
        FirmwarePin pin(t.image);
        t.host.pinned=pin.view;
        assert(pin.view.hostPage(start-4096) && pin.view.hostPage(end) && !pin.view.hostPage(0));
        assert(!pin.view.hostPage(start) && !pin.view.hostPage(end-4096));
        auto &bus=fixture::bus;
        auto &m=page<6 ? bus.boot : page<19 ? static_cast<fixture::Mapping &>(bus) : bus.fifo;
        m.physical=start-4096ull*(page<6 ? page : page<19 ? page-6 : 0);
        auto q=std::make_unique<Queued>(t.driver,t.host);
        assert(!q->reserve(backing,stepTag) && !t.host.claims);
    }
    std::puts("BAR isolation: 20 host DMA pages rejected at the first BAR byte.");
}
}

static void runCardWindow(const Components &c,unsigned fault) {
    using namespace mapped;
    aliases(c);
    Layout layout{};
    Bootstrap image{};
    {
        Trial<> seed(c);
        layout=seed.layout;
        image=seed.image;
    }
    FirmwarePin pin(image);
    auto hw=std::make_unique<Platform>(pin);
    std::unique_ptr<Card> owner;
    Trial<> t(c,Bad::none,false,[&](Host &host,Bootstrap &i) -> Provider & {
        owner=std::make_unique<Card>(hw->prepare(pin,host,layout,i),host);
        return *owner;
    });
    assert(!std::memcmp(&image,&t.image,sizeof(image)));
    if (!fault) refusals(pin,t.host,layout,t.image);
    assert(owner->open() && !owner->close());
#ifdef ORCHARD_RECORD_WINDOW
    ++hw->first.ordinal;
    ++hw->second.generation;
    tableData[0]^=1;
#endif
    auto q=std::make_unique<Queued>(t.driver,*owner);
    assert(q->reserve(backing,stepTag));
    auto *data=fixture::bus.bytes,*fifo=fixture::bus.fifo.bytes;
    assert(t.run(c,true));
    txn={};
    model={};
#ifdef ORCHARD_INSTANCE_WINDOW
    ram.begin(layout,t.host,fault);
    const bool good=runGraphics(*q,GrFault::none,true,true);
#ifdef ORCHARD_RECORD_WINDOW
    tableData[0]^=1;
#endif
    if (good==bool(fault))
        std::fprintf(stderr,"First context: fault=%u clocks=%u evictions=%u phase=%u\n",
                     fault,ram.clocks,ram.evictions,txn.phase);
    assert(good==!fault);
    if (fault) {
        ram.active=false;
        assert(!q->channel() && !q->compose(backing) && !q->step(backing) && !t.driver.usable());
        assert(!owner->close() && !hw->pci.bar.pages[0].unmapped);
        owner->stopped=true;
        assert(owner->close() && !owner->open());
        return;
    }
    ram.finish(*q->channel());
#else
    assert(runGraphics(*q,GrFault::none,true));
#endif
    const auto *in=q->channel();
    assert(in);
    static chan::Image base;
    static graph::Overlay overlay;
    std::vector<uint8_t> scratch(in->reservation.bytes);
    assert(graph::compose(*in,base,overlay,scratch.data(),scratch.size()));
    assert(q->compose(backing) && !q->channel());
    hw->pci.bar.pages[31].tick=[] {
        ap.map();
        if (ap.scheduling) ap.execute();
        ++ap.ops;
    };
    assert(transferTest(t,*q,*in,base,overlay,scratch,0));
    checkDevice<TrainingWindow<Bus>>(t,*q,*in,0,data,fifo);
    assert(!owner->close() && hw->pci.bar.calls==32 && owner->state()==Card::State::exposed);
    owner->stopped=true;
    assert(owner->close() && owner->state()==Card::State::closed && !owner->open());
    std::puts("Card mapping handoff through training, unbind and unload: 24 synthetic responses. No hardware.");
}
static void verifyCardWindow(const Components &c) {
#ifdef ORCHARD_INSTANCE_WINDOW
    for (unsigned fault=1;fault<=29;++fault) runCardWindow(c,fault);
    std::puts("First context: 29 job refusals. No partial state delivered or early BAR release.");
#endif
    runCardWindow(c,0);
}
}
