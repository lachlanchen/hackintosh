// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_CARD_WINDOW) || !defined(ORCHARD_DEVICE_WINDOW) || defined(ORCHARD_COPY_CARD)
#error "Only the isolated, pinned GP106 queue build"
#endif
#include "QueueWindow.hpp"
#include "FrameProbe.hpp"
#include "../../fusion/DomainLease.hpp"
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOMemoryDescriptor.h>

namespace orchard::pascal::frame::acr {
// Lifetime belongs to one serialized, non-interrupt board worker. Nothing
// below enables PCI decoding, bus mastering or power, or infers a grant.
// The reserved VRAM and the boot DMA allocation have distinct tickets.
struct CardPins {
    Device device;
    IODeviceMemory &bar;
    const DomainLease<IOMapper> &domain;
    uint32_t base;
    uint16_t command;
    Grant grant; // Original full reservation, before Space::prepare carves out Mirror.
    Backing backing;
    BootMapping boot;
    Controllers controllers;
    Layout layout;
    const firmware::Bootstrap &image;
#ifdef ORCHARD_RECORD_WINDOW
    // Kernel-owned, read-only inputs. Their storage is needed only through open().
    const route::Snapshot *first,*second;
    gr::program::Tables tables;
#endif
};

// The board supplies the lease, authenticated image and actual independent
// readbacks. It cannot pick register offsets or supply BAR pointers. A
// stopped job, failed attempt or late event is NOT proof of quiescence.
class CardOwner : public QueueOwner {
public:
    explicit CardOwner(const CardPins &p) : pins_(p) {}
    CardOwner(const CardOwner &)=delete;
    CardOwner &operator=(const CardOwner &)=delete;
    enum class State { empty, opening, ready, exposed, invalid, closed, unmapFailed };
    State state() const { return state_; }
    [[nodiscard]] bool open();
    [[nodiscard]] bool close();
protected:
    struct ContextRecords {
        const route::Snapshot *first,*second;
        const gr::program::Tables *tables;
        const gr::program::Plan *plan;
#ifndef ORCHARD_INSTANCE_WINDOW
        firmware::Bytes header;
#endif
    };
    virtual bool leased(const CardPins &) const=0;
    virtual bool admits(const volatile void *,size_t) const=0;
    virtual bool quiesced(const CardPins &) const=0;
    virtual bool authorize(Unit,const Attempt &,const Layout &,const firmware::Bootstrap &)=0;
    virtual bool observe(const Hold &,const firmware::sec2boot::Lease *,firmware::sec2boot::Stamp &)=0;
#ifndef ORCHARD_RECORD_WINDOW
    virtual bool records(const Hold &,const initial::Input &,ContextRecords &)=0;
#endif
    ~CardOwner()=default;
private:
    using Page=channel::FifoPage;
    static constexpr unsigned context=ContextViews::count;
    enum Index : unsigned { sec=context, fb, pmu, fe, gp, selector, slot, cache, dma, data, count };
    struct Mapping {
        IOMemoryMap *handle;
        Page view;
        bool readOnly;
    };
    const CardPins pins_;
    Mapping maps_[count]{};
    unsigned used_=0;
    mutable State state_=State::empty;
    Unit unit_=Unit::sec2;
    Attempt attempt_{};
    bool servicing_=false,contextReady_=false,apertureReady_=false;
    bool invalidate() const;
    bool current() const;
    bool provider() const;
    bool identified() const;
    bool valid(unsigned) const;
    bool bind(unsigned,uint32_t,uint32_t,bool);
    bool drop();
    bool same(const Hold &) const;
    bool same(const Grant &) const;
    bool same(const Backing &) const;
    bool range(unsigned,unsigned) const;
#ifdef ORCHARD_RECORD_WINDOW
#ifndef ORCHARD_INSTANCE_WINDOW
#error "Pinned records require the independent instance aperture"
#endif
    // Like BoundWindow, allocate this nonmovable owner off the kernel stack.
    struct ProgramStore {
        route::Snapshot first,second;
        uint8_t noncontext[312*8],context[518*12],bundle[960*8],methods[1536*8];
        gr::program::Tables tables;
        gr::program::Plan plan;
    } programs_{};
    uint8_t powerCapability_=0;
    bool retainDecode();
    bool decodeCurrent() const;
    bool capturePrograms();
    bool checkPrograms() const;
    bool records(const Hold &,const initial::Input &,ContextRecords &);
#if defined(ORCHARD_HS_REFERENCE) && !defined(KERNEL)
    friend struct RecordFixture;
#endif
#endif
#ifdef ORCHARD_INSTANCE_WINDOW
    enum class Pass { empty, writing, installed, binding, bound, checking, generated, saving, saved };
    struct InstanceStore {
        Pass pass=Pass::empty;
        initial::Mirror *first=nullptr,*second=nullptr;
        uint8_t *scratch=nullptr,*image=nullptr;
        size_t bytes=0;
        uint8_t header[0x30]{};
        const Arena *arena=nullptr;
        const gr::Input *channel=nullptr;
        uint64_t instance=0,root=0,temporary=0,base=0,scratchEnd=0,working=0,length=0,last=0;
        gr::fecs::Binding binding{};
        void clear();
    } store_;
    class InstanceIO;
    bool install(const Hold &,const initial::Input &,InstanceViews &) final;
    bool header(const Hold &,const initial::Input &);
    bool generate(const Hold &,const initial::Input &,gr::fecs::Binding &) final;
    bool saved(const Hold &,const initial::Input &,SavedViews &) final;
#endif

    bool mapping(const Backing &,BootMapping &) final;
    bool acquire(const Controllers &,Unit,const Attempt &,const Layout &,const firmware::Bootstrap &,Views &) final;
    bool held(const Hold &,const firmware::sec2boot::Lease *,firmware::sec2boot::Stamp &) final;
    bool graphics(const Hold &,GraphicsViews &) final;
    bool stable(const Hold &,const GraphicsViews &) final;
    bool bound(const Hold &,const initial::Input &,ContextViews &) final;
    bool aperture(const Hold &,Grant,UploadViews &) final;
    bool owns(const Hold &,Grant,const UploadViews &) final;
};
}
