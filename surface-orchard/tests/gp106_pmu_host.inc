// SPDX-License-Identifier: MIT
#ifdef KERNEL
#error "Host-only IOKit fixture"
#endif
#include <atomic>
#include <mutex>
#include <thread>

constexpr int kIOInterruptTypeEdge=0,kIOInterruptTypePCIMessaged=0x10000,
              kIOInterruptTypePCIMessagedX=0x20000;
struct IOWorkLoop {
    bool own=false,on=false;
    bool inGate() const { return own; }
    bool onThread() const { return on; }
};
struct IOEventSource {
    using Action=void (*)(void *);
};
struct IOInterruptEventSource : IOEventSource {
    IOService *provider=nullptr;
    int index=2;
    Action action=nullptr;
    IOWorkLoop *work=nullptr;
    bool automatic=false,enabled=true;
    IOService *getProvider() const { return provider; }
    int getIntIndex() const { return index; }
    Action getAction() const { return action; }
    IOWorkLoop *getWorkLoop() const { return work; }
    bool getAutoDisable() const { return automatic; }
    bool isEnabled() const { return enabled; }
};

struct IOSimpleLock {
    std::mutex mutex;
    const std::thread::id worker=std::this_thread::get_id();
    unsigned interrupt=0;
    void (*callback)(void *)=nullptr;
    void *owner=nullptr;
};
static void IOSimpleLockLock(IOSimpleLock *l) {
    l->mutex.lock();
    if (l->worker!=std::this_thread::get_id()) return;
    assert(!rig->locked);
    rig->locked=true;
    if (++rig->locks==l->interrupt) {
        assert(l->callback && l->owner);
        l->callback(l->owner);
    }
}
static void IOSimpleLockUnlock(IOSimpleLock *l) {
    if (l->worker==std::this_thread::get_id()) {
        assert(rig->locked);
        rig->locked=false;
    }
    l->mutex.unlock();
}
static std::atomic<unsigned> pauseHandshake{0};
static void IODelay(unsigned us) {
    assert(rig && !rig->locked);
    if (!rig->pause(us)) std::abort();
    if (pauseHandshake.load()==1) {
        pauseHandshake.store(2);
        while (pauseHandshake.load()==2) std::this_thread::yield();
    }
}
#include "../gpu/gp106/PmuHost.hpp"

namespace {
using Host=pp::Host<PowerBus>;
struct Lines {
    IOSimpleLock gate;
    IOWorkLoop loop;
    IOInterruptEventSource source;
    IOMemoryMap master,power;
    static void handler(void *) {}
    pp::Interrupts irq;
    explicit Lines(PowerRig &r)
        :irq{source,loop,gate,r.chip.grants,handler,2,master,power} {
        source.provider=&r.pci;
        source.action=handler;
        source.work=&loop;
        master.acquired=power.acquired=true;
        master.options=power.options=kIOMapInhibitCache;
        master.physical=r.bar.base;
        power.physical=r.bar.base+pp::page;
    }
    ~Lines() {
        assert(!master.unmapped && !power.unmapped && !master.released && !power.released);
    }
};

// Run the secondary action under the same lock, immediately before an
// actual HALT clear. The controller and worker have distinct CPU maps.
struct Signal {
    Lines &b;
    Host &h;
    unsigned fault;
    bool ran=false;
    static void call(void *p) { static_cast<Signal *>(p)->fire(); }
    void fire() {
        using D=pp::Dispatch;
        assert(!ran && rig->locked);
        ran=true;
        auto &chip=rig->chip;
        auto &m=b.master.words;
        auto &masks=chip.grants;
        auto power=[&](PI key)->uint32_t & { return b.power.words[(uint32_t(key)-pp::page)/4]; };
        m[0]=0x136000a1;
        m[0x100/4]=pp::pmuUnit;
        m[0x140/4]=masks.stall;
        m[0x144/4]=masks.nonstall;
        power(PI::irq)=chip.interrupts;
        power(PI::control)=chip.control;
        power(PI::mask)=chip.mask;
        power(PI::destination)=chip.dest;
        power(PI::externalStatus)=chip.external;
        IOInterruptEventSource foreign;
        int count=1;
        assert(chip.interrupts==16 && chip.control==16 && chip.starts==chip.clears+1);
        switch (fault) {
        case 0: break;
        case 1: m[0x100/4]|=1; count=3; break;
        case 2: m[0x100/4]=1; break;
        case 3: break; // Wrong source.
        case 4: count=0; break;
        case 5: count=-1; break;
        case 6: m[0]^=1; break;
        case 7: m[0x140/4]^=1; break;
        case 8: m[0x144/4]^=1; break;
        case 9: m[0x100/4]=UINT32_MAX; break;
        case 10: m[0x104/4]=pp::pmuUnit; break;
        case 11: power(PI::irq)=0; break;
        case 12: power(PI::irq)|=0x02; break;
        case 13: power(PI::irq)|=0x40; break;
        case 14: power(PI::irq)|=0x20; break;
        case 15: power(PI::mask)^=1; break;
        case 16: power(PI::destination)^=1; break;
        case 17: power(PI::externalStatus)=1u<<31; break;
        case 18: ++masks.generation; break;
        case 19: power(PI::control)=0; break;
        case 20: power(PI::control)=UINT32_MAX; break;
        default: std::abort();
        }
        const auto status=power(PI::irq);
        const auto result=h.interruptLocked(fault==3 ? foreign : b.source,count);
        assert(result==(fault==2 ? D::other : fault<2 ? D::workerHalt : D::isolate));
        assert(power(PI::irq)==status && chip.interrupts==16 && !b.power.words[1]);
        if (result==D::isolate) {
            m[0x100/4]=0;
            assert(h.interruptLocked(b.source,1)==D::isolate);
        }
    }
};

static void checkPowerHost() {
    IOMapper system;
    IOMapper::gSystem=&system;
    Buffer image=fixture(0,512,true,true,1);
    image.resize(0x90000,0xff);
    Words at,clear;
    unsigned finish=0;
    {
        PowerRig r(image);
        Lines b(r);
        Host h(r.device,r.lease,r.candidate,b.irq);
        auto result=h.run();
        assert(result.state==PP::completed && r.chip.starts==2 && r.chip.clears==2 &&
               result.transfer==di::Result::traceComplete && !r.locked && !r.claimed);
        at=r.writeLocks;
        for (unsigned i=0;i<at.size();++i)
            if (r.trace[2*i]==uint32_t(PO::clear)) clear.push_back(i);
        assert(clear.size()==2);
        finish=r.locks;
        assert(!at.empty() && at.back()<finish);
        assert(h.run().state==PP::refused && r.locks==finish);
        h.revoke();
    }
    // A PMU signal while the restore routes are still disabled is a
    // controller fault even before the first authorization to write.
    for (auto i:{2u,at.front()}) {
        PowerRig r(image);
        Lines b(r);
        Host h(r.device,r.lease,r.candidate,b.irq);
        Signal event{b,h,0};
        b.gate.interrupt=i;
        b.gate.owner=&event;
        b.gate.callback=[](void *p) {
            auto &e=*static_cast<Signal *>(p);
            assert(rig->locked && !e.ran);
            e.ran=true;
            e.b.master.words[0x100/4]=pp::pmuUnit;
            assert(e.h.interruptLocked(e.b.source,1)==pp::Dispatch::isolate);
            e.h.revokeLocked();
        };
        const auto result=h.run();
        assert(event.ran && !r.ops && !r.locked && result.state==PP::isolated);
        assert(result.transfer==(i==2 ? di::Result::badReceipt : di::Result::interrupted));
        assert(h.run().state==PP::refused);
    }
    for (unsigned i:clear) for (unsigned fault=0;fault<21;++fault) {
        PowerRig r(image);
        Lines b(r);
        Host h(r.device,r.lease,r.candidate,b.irq);
        Signal event{b,h,fault};
        b.gate.interrupt=at[i];
        b.gate.owner=&event;
        b.gate.callback=Signal::call;
        const auto result=h.run();
        assert(event.ran && !r.locked);
        if (fault<3) {
            assert(result.state==PP::completed && r.ops==at.size() && r.chip.clears==2);
        } else {
            assert(result.state==PP::isolated && r.ops==i && r.chip.interrupts==16);
            assert(h.run().state==PP::refused);
        }
    }
    for (unsigned i=0;i<33;++i) {
        PowerRig r(image);
        Lines b(r);
        switch (i) {
        case 0: b.source.provider=&r.owner; break;
        case 1: ++b.source.index; break;
        case 2: b.source.action=[](void *) {}; break;
        case 3: b.source.work=nullptr; break;
        case 4: b.source.automatic=true; break;
        case 5: b.source.enabled=false; break;
        case 6: b.loop.own=true; break;
        case 7: b.loop.on=true; break;
        case 8: r.pci.kind=1; break;
        case 9: r.pci.kind=0x20000; break;
        case 10: r.pci.interruptStatus=-1; break;
        case 11: b.irq.action=nullptr; break;
        case 12: b.irq.index=-1; break;
        case 13: b.power.task++; break;
        case 14: b.power.physical+=4096; break;
        case 15: b.master.options=0; break;
        case 16: b.power.bytes--; break;
        case 17: b.master.extent--; break;
        case 18: b.master.alias=reinterpret_cast<uintptr_t>(b.power.words); break;
        case 19: b.master.alias=reinterpret_cast<uintptr_t>(r.bar.pages[0].words); break;
        case 20: r.chip.grants.stall|=pp::pmuUnit; break;
        case 21: r.chip.grants.nonstall|=pp::pmuUnit; break;
        case 22: ++r.chip.grants.generation; break;
        case 23: ++r.epoch; break;
        case 24: r.candidate.ticket=0; break;
        case 25: break;
        case 26: r.pci.kind=kIOInterruptTypePCIMessaged|kIOInterruptTypePCIMessagedX; break;
        case 27: r.pci.kind=kIOInterruptTypePCIMessaged|1; break;
        case 28: b.master.options|=kIOMapReadOnly; break;
        case 29: b.power.options|=kIOMapReadOnly; break;
        case 30: r.chip.grants.subsystem=pp::Clock::unknown; break;
        case 31: r.chip.grants.block=pp::Clock::unknown; break;
        case 32: b.master.alias=reinterpret_cast<uintptr_t>(&r.chip.grants)&~uintptr_t(4095); break;
        }
        Host h(r.device,r.lease,r.candidate,b.irq);
        if (i==25) h.revoke();
        assert(h.run().state==PP::refused && !r.ops && !r.locked);
        assert(h.run().state==PP::refused && !r.ops);
    }
    // Agreement between hardware and the new restore words is not
    // sufficient if those words changed during the initial ROM comparison.
    for (auto i:{2u,finish}) {
        PowerRig r(image);
        Lines b(r);
        Host h(r.device,r.lease,r.candidate,b.irq);
        b.gate.interrupt=i;
        b.gate.owner=&r;
        b.gate.callback=[](void *p) {
            auto &s=*static_cast<PowerRig *>(p);
            s.chip.grants.stall^=8;
            s.bar.pages[0].words[0x140/4]^=8;
        };
        auto state=h.run().state;
        assert(state==(i==2 ? PP::refused : PP::isolated));
        assert(r.ops==(i==2 ? 0 : at.size()) && !r.locked && h.run().state==PP::refused);
    }
    // Revoke exactly as the worker acquires its authorization, at stores
    // throughout both stages and at the final handoff to the controller.
    for (unsigned i:{1u,at.front(),at[3],at[at.size()/2],at.back(),finish}) {
        PowerRig r(image);
        Lines b(r);
        Host h(r.device,r.lease,r.candidate,b.irq);
        b.gate.interrupt=i;
        b.gate.owner=&h;
        b.gate.callback=[](void *p) { static_cast<Host *>(p)->revokeLocked(); };
        auto state=h.run().state;
        assert(state==(i==1 ? PP::refused : PP::isolated));
        unsigned count=0;
        for (auto n:at) count+=n<i;
        assert(r.ops==count && !r.locked && h.run().state==PP::refused);
    }
    {
        PowerRig r(image);
        Lines b(r);
        Host h(r.device,r.lease,r.candidate,b.irq);
        pauseHandshake.store(1);
        std::thread irq([&] {
            while (pauseHandshake.load()==1) std::this_thread::yield();
            assert(pauseHandshake.load()==2 && h.run().state==PP::refused);
            h.revoke();
            pauseHandshake.store(3);
        });
        auto out=h.run();
        assert(pauseHandshake.load()==3);
        irq.join();
        assert(!r.locked && out.state==PP::isolated && r.chip.starts==1 && !r.chip.clears);
        assert(h.run().state==PP::refused);
        pauseHandshake.store(0);
    }
    IOMapper::gSystem=nullptr;
    std::puts("PPWR host: 33 refusals, 9 interruptions, 44 secondary cases. No device.");
}
}
