// SPDX-License-Identifier: MIT
#pragma once
#include "GrWorkspace.hpp"
#include "TrainingMemory.hpp"
#include "ChannelControl.hpp"

namespace orchard::pascal::frame::acr { class Memory; template<class> class QueueWindow; }
namespace orchard::pascal::channel {
struct Binding {
    uint64_t generation, root, fifo, instance, userd;
    uint32_t channel, group, runQueue, tag;
    Target target=Target::video;
    uint32_t bindWord() const { return 0x80000000u|pageWord(target,instance); }
    bool operator==(const Binding &b) const {
        return generation==b.generation && root==b.root && fifo==b.fifo && instance==b.instance &&
               userd==b.userd && channel==b.channel && group==b.group && runQueue==b.runQueue &&
               tag==b.tag && target==b.target;
    }
};

// Single owner, sleepable worker. No VRAM transfer, binding or queue writes
// to hardware. Never destroy or discard an owner while a channel can run.
class QueueBacking {
public:
    QueueBacking() = default;
    ~QueueBacking();
    QueueBacking(const QueueBacking &) = delete;
    QueueBacking &operator=(const QueueBacking &) = delete;

    // Input mappings must be empty. On success they describe the private
    // allocations. All caller-owned output is scratch until this succeeds.
    IOReturn prepare(IOMapper &, gr::Input &, Image &, gr::Overlay &,
                     uint8_t *workspace, size_t capacity, IOReturn &cleanup);
    TrainingMemory *backing();
    // After checkInitialImage(), before binding and before each submission.
    IOReturn checkQueue(uint64_t root);
    IOReturn discard();
private:
    friend class frame::acr::Memory;
    template<class> friend class frame::acr::QueueWindow;
    friend class QueueControl;
    friend class UserdPort;
    friend class Runlist;
    bool matchesPages(const Mappings &maps) const {
        if (maps.fifoIOVA!=identity_.fifo) return false;
        for (unsigned i=0;i<vm::pages;++i)
            if (maps.training[i]!=training_.pages_[i]) return false;
        return true;
    }
    bool claimed() const { return training_.claimed_; }
    enum class Dispatch { idle, uncertain, online, isolated };
    bool ready() const { return dispatch_==(runlistAttempted_ ? Dispatch::online : Dispatch::idle); }
    bool pinned() const { return dispatch_!=Dispatch::idle; }
    bool drainRing(uint64_t root);
    unsigned verified() const { return training_.next_; }
    IOReturn allocate(IOMapper &, Mappings &);
    // Reserve DMA before starting ACR. Do not expose a usable backing
    // until the independently saved graphics template can be composed.
    IOReturn reserve(IOMapper &,uint32_t,Mappings &,IOReturn &);
    struct Held { IOBufferMemoryDescriptor *data,*fifo; };
    bool reserved(uint32_t,const Mappings &,Held &);
#ifdef ORCHARD_QUEUE_WINDOW
    bool assembled(uint32_t,const Mappings &,Held &);
    bool retired() const {
        return serial_==1 && !claimed() && !pinned() && !poisoned_ && !prepared_ && !root_ &&
            !command_ && !ring_ && !reference_ && !training_.prepared_ &&
            !training_.memory_ && !training_.command_ && !training_.reference_;
    }
#endif
    IOReturn compose(gr::Input &,Image &,gr::Overlay &,uint8_t *,size_t,IOReturn &);
    IOReturn verifyRing();
    TrainingMemory training_;
    IOBufferMemoryDescriptor *ring_ = nullptr;
    IODMACommand *command_ = nullptr;
    uint8_t *reference_ = nullptr;
    uint64_t root_ = 0;
    uint64_t serial_ = 0;
    Binding identity_{};
    Dispatch dispatch_=Dispatch::idle;
    bool prepared_ = false, poisoned_ = false, runlistAttempted_ = false;
};
}
