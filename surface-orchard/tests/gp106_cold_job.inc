// SPDX-License-Identifier: MIT
#include "../gpu/gp106/ColdJob.hpp"
#ifdef ORCHARD_COLD_SERVICE
#include "../gpu/gp106/ColdService.hpp"
#endif

namespace job_fixture {
using orchard::pascal::copy::ColdJob;
using orchard::pascal::copy::Custody;
using orchard::pascal::copy::JobGrant;
using orchard::pascal::copy::JobReport;
#ifdef ORCHARD_COLD_WATCH
#include "gp106_cold_watch.inc"
#endif
#ifdef ORCHARD_COLD_SERVICE
#include "gp106_cold_service.inc"
#endif
#ifdef ORCHARD_COLD_OPEN
#include "gp106_cold_open.inc"
#endif

static unsigned notifyLoss(ColdJob<PowerBus> &worker,Input &x) {
    auto &d=x.allocation.device;
#ifdef ORCHARD_COLD_WATCH
    return requestLoss(worker,d.owner,d.pci);
#else
    return worker.willChange(&d.pci);
#endif
}

static void checkRanges() {
    orchard::pascal::ColdRanges ranges;
    uint8_t area[32]{};
    assert(!ranges.add(nullptr,1) && !ranges.add(area,0));
    assert(!ranges.add(reinterpret_cast<void *>(UINTPTR_MAX-1),2));
    for (unsigned i=0;i<13;++i) {
        assert(!ranges.full() && !ranges.separate(area+26,1));
        assert(ranges.add(area+2*i,2) && !ranges.add(area+2*i+1,2));
    }
    assert(ranges.full() && !ranges.add(area+26,1));
    assert(ranges.separate(area+26,6) && !ranges.separate(area+25,7));
    assert(!ranges.separate(area,27) && !ranges.separate(reinterpret_cast<void *>(UINTPTR_MAX),2));
}

void run(Input &x) {
    auto &d=x.allocation.device;
    auto &pci=d.pci;
    auto &bar=pci.bar;
    for (auto &page:bar.pages) page={};
    bar.calls=0;
    bar.surveying=bar.routing=false;
#if defined(ORCHARD_DMEM_WORDS) && !defined(ORCHARD_COLD_BANK)
    Buffer image=tailImage(512,0xe5);
#else
    Buffer image=coldFirmware();
#endif
    image.resize(0x90000,0xff);
    const PowerHardware shared{pci,d.owner,d.mapper,x.epoch,x.opening!=Opening::prior};
    ColdRig r(image,&shared);
    r.domain.retire(); // only the caller's original mapper lease
    r.p.lease.previous=51;
    auto *table=bar.pages[5].words+0x700/4;
    __builtin_memcpy(table,x.table.second.device,sizeof(x.table.second.device));
    auto &a=x.allocation;
    uint64_t other=0;
    JobGrant g{x.origin,a,x.copy,x.route,x.which==Case::wrongLead ? other : x.lead,
               r.p.lease,r.p.candidate,r.p.chip.grants};

    // Switch only the device model on the final return to zero. The
    // driver should not need another host call to change workers.
    static Input *active;
    assert(!active);
    active=&x;
    x.initial=pci.changeCommand;
    pci.changeCommand=[](IOPCIDevice &dev,uint16_t command) {
        auto &s=*active;
        s.initial(dev,command);
        if (command || dev.command) return;
        board_clock::origin+=board_clock::calls*board_clock::step;
        dev.bar.rom=nullptr;
        dev.bar.postEvent=nullptr;
        dev.bar.postOwner=nullptr;
        for (const auto &p:dev.bar.pages) assert(!p.acquired || (p.unmapped && p.released));
        s.next(s);
        if (s.which==Case::changed) s.ready=0;
        if (s.which==Case::auditAlias)
            dev.bar.pages[1].alias=reinterpret_cast<uintptr_t>(&s.read)&~uintptr_t(4095);
    };

    bool denied=false,uncertain=false;
    auto &dma=fixture::bus;
    alignas(4096) uint8_t replacement[sizeof(Data)];
    __builtin_memset(replacement,0xac,sizeof(replacement));
    const auto pad=(reinterpret_cast<uintptr_t>(image.data()+0x80000)+4095)&~uintptr_t(4095);
    auto *inside=reinterpret_cast<uint8_t *>(pad);
    assert(inside+sizeof(Data)<image.data()+image.size());
    const Buffer prior(inside,inside+sizeof(Data));
    const auto page=reinterpret_cast<uintptr_t>(&x.read)&~uintptr_t(4095);
    switch (x.which) {
        case Case::normal: break;
        case Case::willBefore: denied=true; break;
        case Case::copyWill: case Case::slowCheck: case Case::duplicateCheck: case Case::newOwner: break;
        case Case::returnWill: table[0]=0; break;
        case Case::loseDecode: case Case::loseLead:
        case Case::loseReturn: case Case::loseClose: break;
        case Case::badLength: --g.firmware.image.size; denied=true; break;
        case Case::late: r.event=2; uncertain=true; break;
        case Case::noFifo: x.ready=0; denied=true; break;
        case Case::changed: break;
        case Case::revoked: denied=true; break;
        case Case::incomplete: table[0]=0; break;
        case Case::wrongRoute: ++g.route.lane.engine; break;
        case Case::wrongList: g.route.lane.list^=1; break;
        case Case::wrongReset: g.route.domains.reset=g.route.domains.reset==1 ? 2 : 1; break;
        case Case::earlier: r.when=2; r.fault=11; uncertain=true; break;
        case Case::aliases: bar.pages[0].alias=page; break;
        case Case::badEpoch: --g.copy.generation; denied=true; break;
        case Case::badTag: x.tag=0; denied=true; break;
        case Case::wrongLead: denied=true; break;
        case Case::wrongMask: g.route.domains.reset=3; denied=true; break;
        case Case::changedOwner: r.event=10; uncertain=true; break;
        case Case::noReply: r.when=1; uncertain=true; break;
        case Case::lateReply: r.when=4; uncertain=true; break;
        case Case::postAlias: bar.pages[6].alias=page; uncertain=true; break;
        case Case::auditAlias: break;
        case Case::aliasControl: dma.controls.redirect=inside; break;
        case Case::aliasPayload: dma.redirect=inside; break;
        case Case::replacePayload: dma.redirect=replacement; dma.after=1; break;
        default: std::abort();
    }
#ifdef ORCHARD_COLD_OPEN
    if (x.opening>Opening::success) {
        checkOpen(x,r,g);
        active=nullptr;
        bar.rom=nullptr;
        bar.postOwner=pci.decodeOwner=nullptr;
        bar.postEvent=nullptr;
        return;
    }
#endif
    ColdJob<PowerBus> worker(g,r.p.loop,r.p.gate,r.serial,bar,x.memory,x.read);
#ifdef ORCHARD_COLD_WATCH
    if (x.opening==Opening::success && x.which==Case::normal) {
        watchRefusals(x,r,g);
#ifdef ORCHARD_COLD_SERVICE
        serviceRefusals(x,r,g);
#endif
    }
    powerUp(worker,x,r);
#endif
    if (x.which==Case::revoked) worker.invalidate();
    if (x.which==Case::willBefore) assert(!notifyLoss(worker,x));
    const bool finalCheck=x.which>=Case::slowCheck && x.which<=Case::newOwner;
    const bool notice=finalCheck || x.which==Case::copyWill || x.which==Case::returnWill;
    static ColdJob<PowerBus> *subject;
    static decltype(pci.lifetime) lifetime;
    static decltype(pci.event) original;
    static IOService otherOwner;
    static unsigned visits;
    static unsigned acks;
    if (notice) {
        subject=&worker;
        lifetime=pci.lifetime;
        acks=0;
        original=pci.event;
        visits=0;
        if (finalCheck) pci.event=[](void *ctx,bool writing) -> unsigned {
            const auto result=original ? original(ctx,writing) : 0;
            auto &dev=active->allocation.device;
            if (!dev.pci.client && !dev.pci.refs && !dev.owner.refs && !visits) {
                assert(!writing && !fixture::bus.allocations && !acks);
                ++visits;
                if (active->which==Case::slowCheck) board_clock::origin+=orchard::PowerDrain::sendNs;
                if (active->which==Case::duplicateCheck) assert(!notifyLoss(*subject,*active));
                if (active->which==Case::newOwner) dev.pci.client=&otherOwner;
            }
            return result;
        };
        pci.lifetime=[](void *ctx,unsigned op) {
            if (op==3) {
                assert(!acks);
                assert(notifyLoss(*subject,*active)==orchard::PowerDrain::waitUs);
            }
            return lifetime(ctx,op);
        };
        pci.powerAnswer=[](void *,IOService *owner) {
            const auto &dev=active->allocation.device;
            assert(!acks++ && owner==&dev.owner && !dev.pci.client && !dev.pci.command &&
                   !dev.pci.refs && !dev.owner.refs && !fixture::bus.allocations);
            return int(kIOReturnSuccess);
        };
    }
    assert(worker.releaseAfterReset()==Custody::busy);
    std::thread contender;
    if (x.which==Case::normal) {
        checkRanges();
        pauseHandshake.store(1);
        contender=std::thread([&] {
            while (pauseHandshake.load()==1) std::this_thread::yield();
            assert(pauseHandshake.load()==2);
            assert(worker.run(x.tag).custody==Custody::busy);
            assert(worker.releaseAfterReset()==Custody::busy);
            pauseHandshake.store(3);
        });
    }
#ifdef ORCHARD_COLD_OPEN
    const auto result=x.opening==Opening::success ? worker.openAndRun(x.tag) : worker.run(x.tag);
    assert(worker.openAndRun(x.tag).custody==Custody::busy);
#else
    const auto result=worker.run(x.tag);
#endif
    if (contender.joinable()) {
        assert(pauseHandshake.exchange(4)==3);
        contender.join();
    }
    const bool reset=x.which>=Case::loseDecode;
    const auto expected=denied ? Custody::caller : uncertain || reset ? Custody::isolated :
        (x.which==Case::normal || x.which==Case::copyWill || finalCheck ||
         (x.which>=Case::auditAlias && x.which<=Case::replacePayload)) ?
        Custody::copyClosed : Custody::programmerClosed;
    if (expected!=result.custody || result.copied()!=(x.which==Case::normal)) {
        std::fprintf(stderr,"Cold job %u: expected %u, got %u; PMU %u, copy %u, transitions %zu\n",
                     unsigned(x.which),unsigned(expected),unsigned(result.custody),
                     unsigned(result.power.state),unsigned(result.copy.provider),r.transitions.size());
        std::fprintf(stderr,"Command %x, status %x, maps %u, client %u, outcome %u, setup %x, cleanup %x\n",
                     pci.command,pci.status,unsigned(bar.calls),unsigned(pci.client==&d.owner),
                     unsigned(result.copy.job.transfer),result.copy.job.setup,result.copy.job.cleanup);
        std::abort();
    }
    assert(worker.run(x.tag).custody==Custody::busy);
    if (reset) {
#ifdef ORCHARD_COLD_WATCH
        assert(!retireWatch(worker,d.owner));
#endif
        assert(result.copy.provider==Exit::isolated && pci.client==&d.owner && !x.lead);
        assert(bool(dma.bytes)==(x.which==Case::loseLead || x.which==Case::loseReturn));
        assert(worker.releaseAfterReset()==Custody::isolated);
        x.reset=x.ticket;
        assert(worker.releaseAfterReset()==Custody::isolated);
        x.ready=x.fifo=x.ticket=0;
        assert(worker.releaseAfterReset()==Custody::isolated);
        ++x.epoch;
        pci.command=0x400;
        pci.event=nullptr;
        assert(worker.releaseAfterReset()==Custody::reset);
        assert(pci.command==0x400 && !pci.client && !dma.bytes && !dma.controls.bytes);
    }
    assert(worker.releaseAfterReset()==Custody::busy);
    assert(!notifyLoss(worker,x));
    if (denied) assert(r.transitions.empty() && !r.p.ops && !bar.calls && !pci.command);
    if (x.which>=Case::aliasControl && x.which<=Case::replacePayload) {
        assert(dma.controls.views || dma.views>dma.after);
        assert(result.copy.job.transfer==Outcome::refused && result.copy.job.setup==kIOReturnIOError);
        for (size_t i=0;i<sizeof(replacement);++i)
            assert(inside[i]==prior[i] && replacement[i]==0xac);
    }
    if (notice) {
        using End=orchard::PowerDrain::Exit;
        const auto end=x.which==Case::slowCheck ? End::expired :
            x.which==Case::duplicateCheck ? End::interrupted :
            x.which==Case::newOwner ? End::ackFailed : End::acknowledged;
        assert(acks==unsigned(!finalCheck) && visits==unsigned(finalCheck));
        assert(!pci.command && r.transitions.size()==4 && result.copy.drain==end);
        assert(result.copy.job.complete()==(x.which!=Case::returnWill));
        assert(pci.client==(x.which==Case::newOwner ? &otherOwner : nullptr));
        pci.event=original;
        if (pci.client==&otherOwner) pci.client=nullptr;
        pci.lifetime=lifetime;
        subject=nullptr;
    } else if (reset) assert(result.copy.drain==orchard::PowerDrain::Exit::interrupted);
    else if (denied || uncertain) assert(pci.client==&d.owner);
    else assert(!pci.client && !pci.command && r.transitions.size()==4 &&
                result.copy.drain==orchard::PowerDrain::Exit::complete);
#ifdef ORCHARD_COLD_WATCH
    assert(retireWatch(worker,d.owner)==!uncertain);
    assert(!retireWatch(worker,d.owner));
#endif
    active=nullptr;
    bar.rom=nullptr;
    bar.postOwner=pci.decodeOwner=nullptr;
    bar.postEvent=nullptr;
}
}
