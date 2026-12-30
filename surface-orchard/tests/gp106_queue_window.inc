// SPDX-License-Identifier: MIT
// Real firmware records, RAM register views and IOKit host fixtures.
namespace windowtest {
using Queued=QueueWindow<Bus>;
static constexpr unsigned stepTag=0x13570000;

struct FirmwarePin {
    IOMapper system,mapper,other;
    BootMapping view{};
    explicit FirmwarePin(const Bootstrap &image) {
        auto &bus=fixture::bus;
        bus={};
        IOMapper::gSystem=&system;
        bus.boot.first=high;
        bus.first=high*2;
        constexpr unsigned extent=6*4096;
        auto memory=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,extent,4096);
        assert(memory);
        auto dma=IODMACommand::withSpecification(kIODMACommandOutputHost64,47,4096,IODMACommand::kMapped,
                                                 extent,4096,&mapper);
        assert(dma && dma->setMemoryDescriptor(memory)==kIOReturnSuccess);
        view={&mapper,memory,dma
#ifdef ORCHARD_CARD_WINDOW
              ,0xe0000000
#endif
        };
        std::memcpy(bus.boot.bytes,image.loadPages,sizeof(image.loadPages));
        std::memcpy(bus.boot.bytes+sizeof(image.loadPages),image.unloadPages,sizeof(image.unloadPages));
        assert(dma->synchronize(kIODirectionOut)==kIOReturnSuccess);
    }
    ~FirmwarePin() {
        assert(view.command->complete()==kIOReturnSuccess);
        assert(view.command->clearMemoryDescriptor(false)==kIOReturnSuccess);
        view.command->release();
        view.memory->release();
        auto &b=fixture::bus;
        for (const auto *m:{static_cast<fixture::Mapping *>(&b),&b.fifo,&b.boot,&b.scratch}) {
            assert(!m->bytes && !m->shadow && !m->allocations && !m->commands);
            assert(m->releases==m->detaches && m->releases<=1 && m->bufferRequests<=1);
        }
        IOMapper::gSystem=nullptr;
    }
};

struct Receiver final : Queued::Consumer {
    uint8_t *data=nullptr,*fifo=nullptr;
    orchard::pascal::channel::QueueBacking *queue=nullptr;
    Trial<> *nested=nullptr;
    Engine *cancel=nullptr;
    unsigned deliveries=0;
    bool declined=false;
    bool accept(const Queued::Ready &v) override {
        assert(!deliveries++ && v.input.tag==stepTag && v.arena.contains(v.grant,v.input));
        auto &bus=fixture::bus;
        assert(bus.bytes==data && bus.fifo.bytes==fifo && bus.bufferRequests==1 && bus.fifo.bufferRequests==1);
        assert(graph::inspect(v.input,v.base,v.layout,v.workspace,v.length));
        assert(!std::memcmp(fifo,v.base.fifo,4096));
        assert(!std::memcmp(data+orchard::pascal::vm::pd0*4096,v.layout.pd0,4096));
        assert(v.input.maps.fifoIOVA==bus.fifo.first && bus.writes==2 && bus.fifo.writes==1);
        for (unsigned i=0;i<orchard::pascal::vm::pages;++i)
            assert(v.input.maps.training[i]==bus.first+8192*i);
        auto *m=v.queue.backing();
        assert(m && !m->rootIOVA() && m->checkInitialImage()==kIOReturnSuccess);
        assert(m->rootIOVA()==v.input.maps.training[orchard::pascal::vm::root]);
        assert(v.queue.checkQueue(m->rootIOVA())==kIOReturnSuccess);
        queue=&v.queue;
        if (nested) {
            nested->host.service=nested->host.d.events=false;
            auto a=unload;
            a.issuedUs=nested->host.d.time+1;
            assert(!nested->engine.unload(backing,a) && nested->host.claims==1);
        }
        if (cancel) cancel->cancel();
        return !declined;
    }
};

#ifndef ORCHARD_UPLOAD_WINDOW
static void verifyQueuedWindow(const Components &c) {
    auto &bus=fixture::bus;
    for (unsigned fault=0;fault<62;++fault) {
        Trial<> t(c);
        FirmwarePin pin(t.image);
        t.host.pinned=pin.view;
        const auto q=std::make_unique<Queued>(t.driver,t.host);
        assert(!q->channel() && !q->compose(backing) && !q->retire(backing));
        switch (fault) {
        case 1: t.host.pinned.mapper=nullptr; break;
        case 2: t.host.pinned.mapper=&pin.system; break;
        case 3: t.host.pinned.memory=nullptr; break;
        case 4: t.host.pinned.command=nullptr; break;
        case 5: bus.fifo.physical=bus.boot.cpuPage(3); break;
        case 6: bus.physical=bus.fifo.cpuPage(0); break;
        case 7: bus.boot.bytes[4096]^=1; break;
        case 8: bus.boot.bytes[24575]^=1; break;
        case 9: bus.boot.splitPage=5; break;
        case 10: bus.boot.badCpu=2; break;
        case 11: bus.badSegment=7; break;
        case 12: bus.fifo.failBuffer=true; break;
        case 13: t.host.decline=3; break;
        case 14: bus.boot.shiftSegment=0; break;
        case 15: bus.first=high; break;
        case 16: bus.fifo.first=backing.unload; break;
        }
        const bool reserved=q->reserve(backing,stepTag);
        assert(!q->reserve(backing,stepTag));
        if (fault>=1 && fault<=16) {
            assert(!reserved && !q->begin(backing) && !q->channel() && !t.host.claims);
            continue;
        }
        assert(reserved);
        Receiver receiver;
        receiver.data=bus.bytes;
        receiver.fifo=bus.fifo.bytes;
        assert(t.run(c,true));
        txn={};
        std::memset(&model,0,sizeof(model));
        resetPages();
        if (fault==17) t.host.pinned.mapper=&pin.other;
        if (fault==18) t.host.decline=t.host.matches+7;
        if (fault==19) bus.boot.movePage=5;
        if (fault==20) bus.fifo.shiftSegment=0;
        const bool ran=runGraphics(*q,GrFault::none,true);
        if (fault>=17 && fault<=20) {
            assert(!ran && !q->compose(backing) && !q->deliver(backing,receiver));
            continue;
        }
        assert(ran && q->channel() && !bus.fifo.writes);
        auto tryUnload=[&] {
            t.host.service=t.host.d.events=false;
            auto a=unload;
            a.issuedUs=t.host.d.time+1;
            const auto claims=t.host.claims;
            assert(!t.engine.unload(backing,a) && t.host.claims==claims && !t.driver.usable());
        };
        if (fault==47) {
            tryUnload();
            continue;
        }
        if (fault>=21 && fault<=33) bus.movePage=int(fault-21);
        if (fault==34) bus.boot.movePage=4;
        if (fault==35) bus.fifo.movePage=0;
        if (fault==36) bus.bytes[19]^=2;
        if (fault==37) bus.fifo.failWrite=1;
        if (fault==38) bus.scratch.failReference=true;
        if (fault==39) bus.failWrite=2;
        if (fault==40) bus.boot.bytes[23]^=1;
        const bool composed=q->compose(backing);
        assert(!q->channel() && !q->compose(backing));
        if (fault>=21 && fault<=40) {
            assert(!composed && !q->deliver(backing,receiver) && !receiver.deliveries);
            continue;
        }
        assert(composed);
        if (fault==48) {
            tryUnload();
            continue;
        }
        if (fault==41) bus.fifo.bytes[42]^=1;
        if (fault==42) bus.movePage=3;
        if (fault==43) bus.boot.badSegment=2;
        if (fault==44) pin.mapper.active=false;
        if (fault==45) receiver.declined=true;
        if (fault==49) IOMapper::gSystem=&pin.other;
        if (fault==50) receiver.nested=&t;
        if (fault==51) receiver.cancel=&t.engine;
        auto lease=backing;
        if (fault==46) ++lease.domain;
        const bool accepted=!fault || fault>=52;
        assert(q->deliver(lease,receiver)==accepted);
        assert(!q->deliver(backing,receiver));
        assert(receiver.deliveries==unsigned(accepted || fault==45 || fault==50 || fault==51));
        assert(q->cleanup()==kIOReturnSuccess);
        assert(!q->retire(backing));
        if (!accepted) {
            assert(!t.driver.usable() && t.host.claims==1);
            continue;
        }
        if (fault==52) {
            tryUnload();
            continue;
        }
        if (fault==53) bus.fifo.failComplete=true;
        if (fault==54) bus.failDetach=true;
        assert((receiver.queue->discard()==kIOReturnSuccess)==(fault!=53 && fault!=54));
        if (fault==55) bus.boot.movePage=5;
        if (fault==56) bus.boot.bytes[5]^=1;
        if (fault==57) t.host.pinned.command=nullptr;
        if (fault==58) ++lease.ticket;
        if (fault==59) t.engine.cancel();
        if (fault==60) t.host.decline=t.host.matches+2;
        if (fault==61) IOMapper::gSystem=&pin.other;
        assert(q->retire(lease)==!fault);
        assert(!q->retire(backing));
        if (fault) {
            tryUnload();
            continue;
        }
        t.host.service=t.host.d.events=false;
        auto a=unload;
        a.issuedUs=t.host.d.time+1;
        assert(t.engine.unload(backing,a) && t.through(State::unloaded));
        assert(t.host.claims==2 && !t.driver.usable());
    }
    std::puts("Queued GP106: one 20-page lifetime, 61 refusal and handoff cases, retired before unload. No device access.");
}
#endif
}
