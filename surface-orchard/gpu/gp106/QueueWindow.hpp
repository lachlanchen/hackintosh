// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_QUEUE_WINDOW) || defined(ORCHARD_ACR_DMA) || defined(ORCHARD_COPY_CARD)
#error "Isolated GP106 training preparation only"
#endif
#include "BoundWindow.hpp"
#include "QueueBacking.hpp"
#include "DmaWalk.hpp"
#ifdef ORCHARD_TRAINING_WINDOW
#include "TrainingRun.hpp"
#endif
#ifdef ORCHARD_UPLOAD_WINDOW
#include "Pramin.hpp"
#endif
#ifdef ORCHARD_UPLOAD_SYNC
#include "UploadBarrier.hpp"
#endif
#ifdef ORCHARD_DEVICE_WINDOW
#include "UserdWindow.hpp"
#endif
#include <IOKit/IOMapper.h>
#include <IOKit/IOLib.h>

namespace orchard::pascal::frame::acr {
// The board owner pins the actual boot descriptor, command, device domain,
// framebuffer grant and power lifetime until all users retire. Re-observe
// the original device mapper on every callback, not just its registry ID.
// The owner also keeps the system mapper alive throughout the reservation.
struct BootMapping {
    IOMapper *mapper;
    IOBufferMemoryDescriptor *memory;
    IODMACommand *command;
#ifdef ORCHARD_CARD_WINDOW
    uint32_t bar;
    bool hostPage(uint64_t p) const {
        constexpr uint64_t bytes=16u<<20;
        return bar && !(bar%bytes) && p && !(p%page) && (p<bar || p>=bar+bytes);
    }
#endif
};
#ifdef ORCHARD_UPLOAD_WINDOW
struct UploadViews {
    channel::FifoPage selector,slot;
    struct Aperture {
        volatile uint32_t *words;
        uint64_t barOffset,length;
    } data;
    uint64_t generation,ticket;
#ifdef ORCHARD_UPLOAD_SYNC
    // The FB MMU already has a pinned view in the SEC2 hold.
    channel::FifoPage cache;
#ifdef ORCHARD_DEVICE_WINDOW
    channel::FifoPage dma;
#endif
#endif
};
#ifndef ORCHARD_UPLOAD_SYNC
enum class UploadSync { drain, visibility, invalidate };
#endif
enum class UploadResult { pending, ready, refused };
#endif
class QueueOwner : public ContextOwner {
public:
    virtual bool mapping(const Backing &,BootMapping &)=0;
#ifdef ORCHARD_UPLOAD_WINDOW
    // Same exclusive grant, stopped engines, empty scheduler and uncached
    // mappings through handoff. Quarantine all of them on any failure.
    virtual bool aperture(const Hold &,Grant,UploadViews &)=0;
    virtual bool owns(const Hold &,Grant,const UploadViews &)=0;
#ifdef ORCHARD_UPLOAD_SYNC
    // Board-side completion check only, after the worker has issued and
    // drained the exact register sequence. Never resubmit an operation.
#else
    // Synchronous completion, including posted writes, GPU cache maintenance
    // and the final page-table invalidation. A CPU fence is not sufficient.
#endif
    virtual bool synchronize(const Hold &,Grant,const UploadViews &,UploadSync)=0;
#ifdef ORCHARD_DEVICE_WINDOW
    // Retain all reservations, including the boot mappings, on failure.
    // Silent hardware or a missing device is not confirmation of reset.
    virtual void isolate(const Hold &,Grant)=0;
    virtual bool resetConfirmed(const Hold &,Grant) const=0;
#endif
#endif
protected:
    ~QueueOwner()=default;
};

// Allocate off-stack and keep the object alive through any quarantine.
// QueueBacking's normal fresh-allocation path may NOT run after FECS:
// the placement already covers the original thirteen pages and FIFO.
template<class Words>
class QueueWindow final {
    using Turn=firmware::sec2boot::ControllerTurn;
    using Engine=BootstrapEngine::State;
    using Phase=Space::Phase;
    using Held=channel::QueueBacking::Held;
    static constexpr unsigned total=6+vm::pages+1;
    static_assert(total==20);
public:
    using State=typename BoundWindow<Words>::State;
    struct Ready {
        channel::QueueBacking &queue;
        const Arena &arena;
        Grant grant;
        const gr::Input &input;
        const channel::Image &base;
        const gr::Overlay &layout;
        const uint8_t *workspace;
        size_t length;
    };
    class Consumer {
    public:
        virtual bool accept(const Ready &)=0;
    protected:
        ~Consumer()=default;
    };
    QueueWindow(ControllerWindow<Words> &controller,QueueOwner &owner)
        : controller_(controller),space_(controller.space()),owner_(owner),graphics_(controller,owner) {}
    QueueWindow(const QueueWindow &)=delete;
    QueueWindow &operator=(const QueueWindow &)=delete;
    ~QueueWindow() {
        if (workspace_) {
            bzero(workspace_,length_);
            IOFree(workspace_,length_);
        }
    }
    State state() const { return graphics_.state(); }
    [[nodiscard]] bool reserve(const Backing &,uint32_t);
    [[nodiscard]] bool begin(const Backing &);
    [[nodiscard]] bool step(const Backing &);
    [[nodiscard]] bool place(const Backing &,const gr::Routing &);
    // Non-null only until the one handoff. No discovery of a partially
    // populated queue, and no second chance to publish the same run.
    const gr::Input *channel() const {
        return phase_==Progress::placed && space_.phase_==Phase::training && !busy_ ?
            graphics_.channel() : nullptr;
    }
    [[nodiscard]] bool compose(const Backing &);
#ifdef ORCHARD_UPLOAD_WINDOW
    [[nodiscard]] UploadResult upload(const Backing &);
#endif
    [[nodiscard]] bool deliver(const Backing &,Consumer &);
    // After a successful handoff and confirmed unbinding, never on a timeout.
    [[nodiscard]] bool retire(const Backing &);
    IOReturn cleanup() const { return cleanup_; }
private:
#ifdef ORCHARD_TRAINING_WINDOW
    template<class> friend class TrainingWindow;
    bool advanceRun(const Backing &,TrainingRun &,bool cancel);
#ifdef ORCHARD_RESIDENT_WINDOW
#ifdef ORCHARD_DEVICE_WINDOW
    enum class Check { lease, running };
    bool pinned(const Backing &b,const channel::Binding &id) { return resident(b,id,Check::lease); }
    bool resident(const Backing &b,const channel::Binding &id,Check check=Check::running) {
#else
    bool resident(const Backing &b,const channel::Binding &id) {
#endif
        const auto &h=controller_.hold_;
        const auto &v=transfer_.views;
        auto liveLease=[&] {
            firmware::sec2boot::Stamp now{};
            if (!busy_ || phase_!=Progress::delivered || transfer_.stage!=Stage::ready ||
                space_.phase_!=Phase::training || !(id==queue_.identity_) ||
                id.generation!=v.generation || v.ticket!=space_.grant_.ticket ||
                !same(b) || !owner_.owns(h,space_.grant_,v) || !live(b) ||
                !owner_.held(h,nullptr,now) || !live(b) ||
                now.generation!=h.attempt.generation || now.us<controller_.last_) return false;
            controller_.last_=now.us;
            return true;
        };
#ifdef ORCHARD_DEVICE_WINDOW
        if (check==Check::lease) return liveLease();
#endif
        return liveLease() && graphics_.resident(h,id,v.slot) && liveLease();
    }
#endif
#endif
    enum class Progress { empty, reserved, started, placed, composed, delivered, retired, failed };
    ControllerWindow<Words> &controller_;
    Space &space_;
    QueueOwner &owner_;
    BoundWindow<Words> graphics_;
    channel::QueueBacking queue_;
    channel::Mappings maps_{};
    BootMapping pin_{};
    IOMapper *system_=nullptr;
    Held held_{};
    uint64_t physical_[total]{};
    uint32_t tag_=0;
    Progress phase_=Progress::empty;
    bool busy_=false;
    IOReturn cleanup_=kIOReturnSuccess;
    channel::Image base_{};
    gr::Overlay layout_{};
    uint8_t *workspace_=nullptr;
    size_t length_=0;
#ifdef ORCHARD_UPLOAD_WINDOW
    enum class Stage { acquire, fill, publish, compare, finish, ready };
    enum class Access { temporary, empty, read, write };
    enum class Region { instance, userd, list, workspace };
    struct Transfer {
        Stage stage=Stage::acquire;
        UploadViews views{};
        uint32_t selector=0;
        uint64_t start=0,instance=0,userd=0,list=0,workspace=0;
        size_t cursor=0;
    } transfer_;
    bool startUpload(const Backing &,const gr::Input &);
    bool uploadHeld(const Backing &);
    bool selected() const;
#ifdef ORCHARD_UPLOAD_SYNC
    struct BarrierIO {
        QueueWindow &q;
        const Backing &b;
        uint64_t started;
#ifdef ORCHARD_DEVICE_WINDOW
        const channel::Binding *liveId=nullptr;
        uint32_t expected=0;
        bool stopped=false;
#endif
        bool active();
        bool read(uint32_t,uint32_t &);
        bool write(uint32_t,uint32_t);
        bool pause(unsigned);
    };
#endif
    bool flush(const Backing &,UploadSync);
    bool select(const Backing &,uint32_t);
    bool visit(const Backing &,Region,Access);
    bool batch(const Backing &,const gr::Input &);
#endif
#ifdef ORCHARD_DEVICE_WINDOW
#include "QueuePorts.inc"
#endif

    bool fail() {
        phase_=Progress::failed;
        controller_.boot().cancel();
        return false;
    }
    bool live(const Backing &) const;
    bool same(const Backing &);
    bool pages(const Backing &,bool first,bool firmwareOnly);
    bool verify(const Backing &,bool first=false,bool built=false);
    bool saved(const gr::Input *) const;
};

template<class Words>
bool QueueWindow<Words>::live(const Backing &b) const {
    return phase_!=Progress::failed && controller_.usable() && space_.same(b) &&
        (phase_==Progress::empty ?
            controller_.boot().state()==Engine::idle && space_.phase_==Phase::confirmed :
            controller_.boot().state()==Engine::service);
}

template<class Words>
bool QueueWindow<Words>::same(const Backing &b) {
    BootMapping now{};
    return live(b) && __atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE)==system_ &&
        owner_.mapping(b,now) && now.mapper==pin_.mapper && now.memory==pin_.memory &&
#ifdef ORCHARD_CARD_WINDOW
        now.bar==pin_.bar &&
#endif
        now.command==pin_.command && !now.mapper->isInactive() && now.mapper->getPageSize()==page &&
        now.mapper->metaCast("AppleVTDDeviceMapper") && system_!=now.mapper &&
        __atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE)==system_ && live(b);
}

template<class Words>
bool QueueWindow<Words>::verify(const Backing &b,bool first,bool built) {
    Held observed{};
    if (!same(b) || !(built ? queue_.assembled(tag_,maps_,observed) :
                              queue_.reserved(tag_,maps_,observed)) ||
        !observed.fifo || !observed.data ||
        (!first && (held_.data!=observed.data || held_.fifo!=observed.fifo))) return false;
    if (first) held_=observed;
    return pages(b,first,false);
}

template<class Words>
bool QueueWindow<Words>::pages(const Backing &b,bool first,bool firmwareOnly) {
    uint64_t io[6]{};
    if (!live(b) || vm::walk(*pin_.command,*pin_.memory,io)!=kIOReturnSuccess ||
        pin_.command->synchronize(kIODirectionIn)!=kIOReturnSuccess) return false;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const auto &image=controller_.image_;
    const auto *data=static_cast<const uint8_t *>(pin_.memory->getBytesNoCopy());
    static_assert(sizeof(image.loadPages)+sizeof(image.unloadPages)==6*page);
    if (!data || (reinterpret_cast<uintptr_t>(data)&(page-1)) ||
        __builtin_memcmp(data,image.loadPages,sizeof(image.loadPages)) ||
        __builtin_memcmp(data+sizeof(image.loadPages),image.unloadPages,sizeof(image.unloadPages)) ||
        !live(b)) return false;
    // Compare all three descriptors in one namespace. A distinct IOVA
    // can still point at a firmware or training page owned by another map.
    for (unsigned n=0;n<(firmwareOnly ? 6 : total);++n) {
        const bool fifo=n==total-1;
        const auto addr=n<6 ? io[n] : fifo ? maps_.fifoIOVA : maps_.training[n-6];
        if (n<6 && addr!=(n==5 ? b.unload : b.load[n])) return false;
        const auto p=pin_.mapper->mapToPhysicalAddress(addr);
#ifdef ORCHARD_CARD_WINDOW
        if (!pin_.hostPage(p)) return false;
#endif
        if (!p || p%page || pin_.mapper->mapToPhysicalAddress(addr+page-1)!=p+page-1) return false;
        auto &memory=*(n<6 ? pin_.memory : fifo ? held_.fifo : held_.data);
        const unsigned index=n<6 ? n : fifo ? 0 : n-6;
        IOByteCount span=0;
        if (memory.getPhysicalSegment(index*page,&span,kIOMemoryMapperNone)!=p ||
            span<page || span>memory.getLength()-index*page) return false;
        if (first) {
            for (unsigned i=0;i<n;++i) if (physical_[i]==p) return false;
            physical_[n]=p;
        } else if (p!=physical_[n]) return false;
    }
    return same(b);
}

template<class Words>
bool QueueWindow<Words>::reserve(const Backing &b,uint32_t tag) {
    Turn worker(busy_);
    if (!worker || phase_!=Progress::empty) return false;
    Turn boot(controller_.boot().busy_);
    system_=__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE);
    if (!boot || !system_ || !tag || &controller_.device_!=&owner_ || !live(b) || !owner_.mapping(b,pin_) ||
        !pin_.mapper || !pin_.memory || !pin_.command || !same(b)) return fail();
    tag_=tag;
    if (queue_.reserve(*pin_.mapper,tag,maps_,cleanup_)!=kIOReturnSuccess ||
        !verify(b,true) || !verify(b)) return fail();
    phase_=Progress::reserved;
    return true;
}

template<class Words>
bool QueueWindow<Words>::begin(const Backing &b) {
    Turn worker(busy_);
    if (!worker || phase_!=Progress::reserved) return false;
    if (!verify(b) || !graphics_.begin(b) || !same(b)) return fail();
    phase_=Progress::started;
    return true;
}

template<class Words>
bool QueueWindow<Words>::step(const Backing &b) {
    Turn worker(busy_);
    if (!worker || (phase_!=Progress::started && phase_!=Progress::placed) ||
        state()==State::complete) return false;
    if (!same(b) || !graphics_.step(b)) return fail();
    // No owner callback between detaching the saved FECS context and
    // acquiring the queue's independent veto on PMU unload.
    if (state()==State::complete) {
        if (phase_!=Progress::placed || space_.phase_!=Phase::placed) return fail();
        space_.phase_=Phase::training;
    }
    return same(b) || fail();
}

template<class Words>
bool QueueWindow<Words>::place(const Backing &b,const gr::Routing &route) {
    Turn worker(busy_);
    if (!worker || phase_!=Progress::started) return false;
    if (!verify(b) || !graphics_.place(b,route,maps_,tag_) || !verify(b)) return fail();
    phase_=Progress::placed;
    return true;
}

template<class Words>
bool QueueWindow<Words>::saved(const gr::Input *in) const {
    const auto *arena=space_.channelArena();
    return space_.phase_==Phase::training && arena && in && in==graphics_.channel() && in->tag==tag_ &&
        arena->contains(space_.grant_,*in) && !__builtin_memcmp(&maps_,&in->maps,sizeof(maps_));
}

template<class Words>
bool QueueWindow<Words>::compose(const Backing &b) {
    Turn worker(busy_);
    if (!worker || phase_!=Progress::placed) return false;
    Turn boot(controller_.boot().busy_);
    const auto *in=graphics_.channel();
    if (!boot || !saved(in) || !verify(b) || !saved(in)) return fail();
    length_=in->reservation.bytes;
    workspace_=static_cast<uint8_t *>(IOMalloc(length_));
    if (!workspace_ || !saved(in) || !verify(b)) return fail();
    auto copy=*in;
    if (queue_.compose(copy,base_,layout_,workspace_,length_,cleanup_)!=kIOReturnSuccess ||
        !verify(b,false,true) || !saved(in) ||
        !gr::inspect(*in,base_,layout_,workspace_,length_)) return fail();
    phase_=Progress::composed;
    return true;
}

template<class Words>
bool QueueWindow<Words>::deliver(const Backing &b,Consumer &consumer) {
    Turn worker(busy_);
    if (!worker || phase_!=Progress::composed) return false;
#ifdef ORCHARD_UPLOAD_WINDOW
    if (transfer_.stage!=Stage::ready) return false;
#endif
    Turn boot(controller_.boot().busy_);
    const auto *in=graphics_.channel();
    if (!boot || !saved(in) || !verify(b,false,true) || !saved(in) ||
        !gr::inspect(*in,base_,layout_,workspace_,length_)) return fail();
#ifdef ORCHARD_UPLOAD_WINDOW
    if (!uploadHeld(b) || !selected()) return fail();
#endif
    phase_=Progress::delivered;
    // The consumer owns retirement from this point, including on failure.
    return (consumer.accept(Ready{queue_,space_.arena_,space_.grant_,*in,base_,layout_,workspace_,length_}) &&
            same(b) && space_.phase_==Phase::training) || fail();
}

template<class Words>
bool QueueWindow<Words>::retire(const Backing &b) {
    Turn worker(busy_);
    if (!worker || phase_!=Progress::delivered || !queue_.retired()) return false;
    Turn boot(controller_.boot().busy_);
    held_={};
    if (!boot || space_.phase_!=Phase::training || !same(b) || !pages(b,false,true) ||
        space_.phase_!=Phase::training || !queue_.retired()) return fail();
    phase_=Progress::retired;
    space_.phase_=Phase::placed;
    return true;
}

#ifdef ORCHARD_UPLOAD_WINDOW
#include "UploadWindow.inc"
#endif
#ifdef ORCHARD_TRAINING_WINDOW
template<class Words>
bool QueueWindow<Words>::advanceRun(const Backing &b,TrainingRun &run,bool cancel) {
    Turn worker(busy_);
    Turn boot(controller_.boot().busy_);
    if (!worker || !boot || phase_!=Progress::delivered || !same(b) ||
        !saved(graphics_.channel()) || !queue_.backing() || !pages(b,false,false))
        return fail();
    // This is the only turn that may release the fourteen queue pages.
    // Never translate them again after TrainingRun has stopped the channel.
    if (cancel) run.cancel();
    else run.advance();
    if (!same(b) || !saved(graphics_.channel())) return fail();
    if (run.state()==TrainingRun::State::finished)
        return (run.release()==TrainingRun::Release::released && queue_.retired()) || fail();
    return (queue_.claimed() && queue_.backing() && pages(b,false,false)) || fail();
}
#endif
}
