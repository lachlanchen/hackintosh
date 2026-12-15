// SPDX-License-Identifier: GPL-2.0-only
// Compile the staged station methods over a simulated DMA command.
#ifdef KERNEL
#error Host test only
#endif
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
#include "MarvellW8897FirmwareProtocol.hpp"

using t_void = void;
using t_u8 = uint8_t;
using t_u32 = uint32_t;
using t_u64 = uint64_t;
using UInt64 = uint64_t;
using UInt32 = uint32_t;
using IOReturn = int;
enum mlan_status { MLAN_STATUS_SUCCESS, MLAN_STATUS_FAILURE };
enum moal_dma_sync_direction_t {
    MOAL_DMA_SYNC_BIDIR, MOAL_DMA_SYNC_TO_DEVICE, MOAL_DMA_SYNC_FROM_DEVICE
};
constexpr t_u32 kDmaFromDevice = 2;
constexpr unsigned kernel_task = 1, kIODirectionOut = 2, kIODirectionIn = 1,
    kIODirectionInOut = 3, kRegisterBar = 2;
#ifndef ORCHARD_MAPPED
constexpr unsigned kIOMemoryPhysicallyContiguous = 8, kIODMACommandOutputHost64 = 9;
#endif
constexpr IOReturn kIOReturnSuccess = 0;

struct DmaMapping;
#ifdef ORCHARD_MAPPED
struct IODMACommand;
namespace orchard::radio {
// The real mapper/PCI implementation is exercised by radio_mapper_adapter.
// Here inject invalidations at the station's own synchronization boundaries.
struct StationDomain {
    bool usable = true;
    void invalidate() { usable = false; }
    bool live() const { return usable; }
    bool current() const { return usable; }
    bool quarantined() const { return false; }
    bool quiesce();
    IODMACommand *command(unsigned size);
};
}
struct TestController {
    orchard::radio::StationDomain domain;
    orchard::radio::StationDomain &stationDomain() { return domain; }
};
#endif
struct Context {
    std::mutex *mappingLock;
    DmaMapping *mappings, *reusableRxMappings;
    t_u32 reusableRxCount;
    t_u64 reusableRxHits, rxMappingsCreated;
    bool shuttingDown;
#ifdef ORCHARD_MAPPED
    TestController owner;
    TestController *controller = &owner;
#endif
};
bool isShuttingDown(Context *h) { return h->shuttingDown; }
void IOLockLock(std::mutex *lock) { lock->lock(); }
void IOLockUnlock(std::mutex *lock) { lock->unlock(); }
void IOSleep(unsigned) { assert(false); }
void IODelay(unsigned) { assert(false); }

namespace {
enum Fault {
    None, Alloc, Buffer, NoBytes, NoCommand, Prepare, Query, Split,
    Shift, Short, Long, Offset, Zero, Misaligned, Overflow, Upper, Sync,
    LossOnSync, LossOnMap, CompletionError, ClearError
};
struct State {
    Fault fault = None;
    unsigned affected = 1, calls = 0, inputs = 0, outputs = 0, writes = 0, stopped = 0;
};
thread_local State state;
std::atomic<unsigned> active{}, serial{};
void *allocate(size_t n) {
    if (state.fault == Alloc) return nullptr;
    ++active;
    return std::calloc(1, n);
}
void deallocate(void *p) { assert(p && active--); std::free(p); }
}

struct IOBufferMemoryDescriptor {
    std::vector<t_u8> bytes;
    unsigned length;
    bool attached;
#ifdef ORCHARD_MAPPED
    static IOBufferMemoryDescriptor *inTaskWithOptions(unsigned task, unsigned flags,
                                                       unsigned size, unsigned alignment) {
        assert(task == kernel_task && (flags == kIODirectionInOut || flags == kIODirectionOut) &&
               size && size <= 32768 && alignment == 4096);
#else
    static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(unsigned task, unsigned flags,
                                                            unsigned size, t_u64 mask) {
        assert(task == kernel_task && (flags & kIOMemoryPhysicallyContiguous) &&
               size && size <= 32768 && mask == UINT32_MAX);
#endif
        if (state.fault == Buffer) return nullptr;
        ++active;
        return new IOBufferMemoryDescriptor{std::vector<t_u8>(size), size, false};
    }
    void *getBytesNoCopy() { return state.fault == NoBytes ? nullptr : bytes.data(); }
    void setLength(unsigned n) { assert(!attached && n <= bytes.size()); length = n; }
    void release() { assert(!attached && active--); delete this; }
};

struct IODMACommand {
    enum { kMapped = 3 };
    struct Segment64 { UInt64 fIOVMAddr, fLength; };
    IOBufferMemoryDescriptor *descriptor{};
    const UInt64 address = 0x10000000ULL + (++serial * 0x8000ULL);

#ifdef ORCHARD_MAPPED
    orchard::radio::StationDomain *owner = nullptr;
    bool completed = false;
    static IODMACommand *forOwner(orchard::radio::StationDomain *domain, unsigned size) {
        assert(domain && domain->current() && size && size <= 32768);
        if (state.fault == NoCommand) return nullptr;
        ++active;
        auto *cmd = new IODMACommand;
        cmd->owner = domain;
        return cmd;
    }
#else
    static IODMACommand *withSpecification(unsigned host, unsigned bits, unsigned segment,
                                           unsigned mode, unsigned size, unsigned alignment) {
        assert(host == kIODMACommandOutputHost64 && bits == 32 && segment && mode == kMapped &&
               size >= segment && alignment == 256);
        if (state.fault == NoCommand) return nullptr;
        ++active;
        return new IODMACommand;
    }
#endif
    int setMemoryDescriptor(IOBufferMemoryDescriptor *d, bool prepare) {
        assert(!descriptor && d && prepare && !d->attached);
        if (state.fault == Prepare) return -1;
        descriptor = d;
        d->attached = true;
#ifdef ORCHARD_MAPPED
        if (state.fault == LossOnMap) owner->invalidate();
#endif
        return 0;
    }
    int gen64IOVMSegments(UInt64 *pos, Segment64 *out, UInt32 *count) {
        assert(descriptor && !*pos && *count == 1 && descriptor->attached);
        *pos = descriptor->length;
        *out = {address, *pos};
        if (++state.calls != state.affected) return 0;
        switch (state.fault) {
        case Query: return -1;
        case Split: *count = 2; break;
        case Shift: out->fIOVMAddr += 256; break;
        case Short: --out->fLength; break;
        case Long: ++out->fLength; break;
        case Offset: --*pos; break;
        case Zero: out->fIOVMAddr = 0; break;
        case Misaligned: out->fIOVMAddr += 1; break;
        case Overflow: out->fIOVMAddr = 0xffffff00u; break;
        case Upper: out->fIOVMAddr = 1ULL << 32; break;
        default: break;
        }
        return 0;
    }
    int synchronize(unsigned direction) {
        assert(descriptor && descriptor->attached);
#ifdef ORCHARD_MAPPED
        if (state.fault == LossOnSync) owner->invalidate();
#endif
        if (direction == kIODirectionIn) ++state.inputs;
        else { assert(direction == kIODirectionOut); ++state.outputs; }
        return state.fault == Sync ? -1 : 0;
    }
#ifdef ORCHARD_MAPPED
    IOBufferMemoryDescriptor *getMemoryDescriptor() { return descriptor; }
    int complete() {
        assert(descriptor && descriptor->attached && !completed);
        completed = true;
        return state.fault == CompletionError ? -1 : 0;
    }
    int clearMemoryDescriptor(bool autoComplete) {
        assert(!autoComplete && completed && descriptor && descriptor->attached);
        descriptor->attached = false;
        descriptor = nullptr;
        completed = false;
        return state.fault == ClearError ? -1 : 0;
    }
#else
    void clearMemoryDescriptor(bool complete) {
        assert(complete && descriptor && descriptor->attached);
        descriptor->attached = false;
        descriptor = nullptr;
    }
#endif
    void release() { assert(!descriptor && active--); delete this; }
};
#include "StationSpan.hpp"
#ifdef ORCHARD_MAPPED
IODMACommand *orchard::radio::StationDomain::command(unsigned size) {
    return current() ? IODMACommand::forOwner(this, size) : nullptr;
}
bool orchard::radio::StationDomain::quiesce() { ++state.stopped; return true; }
#endif

struct IOPCIDevice {
    void setBusMasterEnable(bool enabled) { assert(!enabled); ++state.stopped; }
};
struct MarvellW8897PciBarState {};
namespace MarvellW8897Transport {
bool readReg32FromBar(const MarvellW8897PciBarState &, unsigned, uint32_t, uint32_t &) {
    assert(false);
    return false;
}
bool writeReg32ToBar(const MarvellW8897PciBarState &, unsigned, uint32_t, uint32_t) {
    ++state.writes;
    return true;
}
}

#include "station-span.inc"

#ifdef ORCHARD_STATION_RING
#include "station_ring.h"

namespace {
std::mutex stationLock;
Context stationContext;
unsigned failedOutboundSyncs;
unsigned failedInboundSyncs;
}

void station_test_refuse_tx(unsigned reason) {
    assert(reason < 4 && state.fault == None);
    const Fault cause[] = {Alloc, Sync, Overflow, Shift};
    state.fault = cause[reason];
    state.affected = state.calls + (state.fault == Shift ? 2 : 1);
    if (state.fault == Shift || state.fault == Sync) ++failedOutboundSyncs;
}

uint64_t station_test_alloc(uint8_t **out, uint32_t n) {
    stationContext.mappingLock = &stationLock;
    t_u64 address = 0;
    assert(!allocDmaCallback(&stationContext, n, out, &address) && address && *out);
    return address;
}

void station_test_free(uint8_t *caller, uint64_t address, uint32_t n) {
    assert(!freeDmaCallback(&stationContext, n, caller, address));
}

uint64_t station_test_map(uint8_t *caller, uint32_t n, uint32_t direction) {
    stationContext.mappingLock = &stationLock;
    t_u64 address = 0;
    auto status = mapCallback(&stationContext, caller, &address, n, direction);
    if (state.fault != None) {
        assert(status == MLAN_STATUS_FAILURE && !address && direction == 1);
        state.fault = None;
        return 0;
    }
    assert(status == MLAN_STATUS_SUCCESS);
    assert(address && !(address & 255) && direction && direction <= 2);
    return address;
}

uint8_t *station_test_device(uint64_t address, uint32_t n) {
    std::lock_guard<std::mutex> guard(stationLock);
    DmaMapping *found = nullptr;
    for (auto *m = stationContext.mappings; m; m = m->next) {
        if (m->address != address) continue;
        assert(!found && m->size == n && m->caller && m->caller != m->bytes);
        assert(!m->owned && m->descriptorSet && m->command->descriptor == m->buffer);
        assert(m->command->address == address);
        found = m;
    }
    assert(found);
    return found->bytes;
}

void station_test_refuse_rx(unsigned reason) {
    assert(reason < 3 && state.fault == None);
    const Fault cause[] = {Query, Sync, Shift};
    state.fault = cause[reason];
    state.affected = state.calls + (state.fault == Shift ? 2 : 1);
    if (reason) ++failedInboundSyncs;
}

int station_test_receive(uint8_t *p, uint64_t addr, uint32_t n, uint32_t direction) {
    const auto *before = station_test_device(addr, n);
    auto status = receiveCallback(&stationContext, p, addr, n, direction);
    if (state.fault != None) {
        assert(status == MLAN_STATUS_FAILURE && before == station_test_device(addr, n));
        for (uint32_t i = 0; i < n; ++i) assert(p[i] == 0xcc);
        state.fault = None;
        return 0;
    }
    assert(status == MLAN_STATUS_SUCCESS);
    return 1;
}

int station_test_unmap(uint8_t *p, uint64_t addr, uint32_t n, uint32_t direction) {
    return unmapCallback(&stationContext, p, addr, n, direction) == MLAN_STATUS_SUCCESS;
}

void station_test_drained(unsigned writes, unsigned receives, unsigned slots) {
    assert(!stationContext.mappings && !stationContext.reusableRxCount);
    assert(stationContext.rxMappingsCreated == slots && stationContext.reusableRxHits == receives);
    assert(state.inputs == receives + failedInboundSyncs && state.outputs == writes + failedOutboundSyncs);
    assert(!active);
    std::printf("Station callbacks: %u TX, %u RX, %u drained slots. Synthetic addresses only.\n",
                writes, receives, slots);
    state = {};
    stationContext.rxMappingsCreated = stationContext.reusableRxHits = 0;
    failedOutboundSyncs = failedInboundSyncs = 0;
}
#else
namespace {
constexpr unsigned bytes = 3072;
constexpr Fault badRanges[] = {Query, Split, Short, Long, Offset, Zero, Misaligned, Overflow, Upper};

void firmware(Fault problem, unsigned query = 1) {
    IOPCIDevice pci;
    MarvellW8897PciBarState bars;
    state = {problem, query};
#ifdef ORCHARD_MAPPED
    orchard::radio::StationDomain domain;
    PcieFirmwareDevice sender(&pci, bars, domain);
#else
    PcieFirmwareDevice sender(&pci, bars);
#endif
    uint8_t synthetic[2560]{};
    if (problem == None) {
        for (unsigned n = 256; n <= sizeof(synthetic); n += 256) {
            assert(sender.transmit(synthetic, n));
            assert(!sender.transmit(synthetic, n));
            sender.finish(true);
        }
        assert(!state.stopped && state.writes == 40 && state.outputs == 10);
    } else {
        assert(!sender.transmit(synthetic, sizeof(synthetic)));
        assert(!state.writes && state.stopped <= 1);
    }
}

void failures() {
    std::mutex lock;
    Context h{};
    h.mappingLock = &lock;
    uint8_t caller[bytes]{};
    t_u64 addr = 1;
    auto failed = [&](Fault problem, unsigned attempt) {
        state = {problem, attempt};
        assert(mapCallback(&h, caller, &addr, bytes, 1) == MLAN_STATUS_FAILURE);
        assert(!addr && !active && !h.mappings);
        if (problem != Alloc) firmware(problem, attempt);
        assert(!active);
    };
    for (Fault f : {Alloc, Buffer, NoBytes, NoCommand, Prepare, Sync}) failed(f, 1);
    for (Fault f : badRanges) { failed(f, 1); failed(f, 2); }
    failed(Shift, 2);
    firmware(None);
#ifdef ORCHARD_MAPPED
    for (Fault f : {LossOnMap, LossOnSync}) {
        firmware(f);
        Context fresh{};
        fresh.mappingLock = &lock;
        state = {f};
        assert(mapCallback(&fresh, caller, &addr, bytes, 1) == MLAN_STATUS_FAILURE);
        assert(!addr && !fresh.owner.domain.live() && !fresh.mappings && !active);
    }
    for (Fault f : {LossOnSync, CompletionError, ClearError}) {
        Context fresh{};
        fresh.mappingLock = &lock;
        state = {};
        assert(!mapCallback(&fresh, caller, &addr, bytes, 2));
        std::memset(caller, 0x19, bytes);
        state = {f};
        if (f == LossOnSync) {
            assert(receiveCallback(&fresh, caller, addr, bytes, 2) == MLAN_STATUS_FAILURE);
            assert(fresh.mappings && !fresh.reusableRxCount);
            for (auto byte : caller) assert(byte == 0x19);
        }
        assert(!unmapCallback(&fresh, caller, addr, bytes, 2));
        assert(!fresh.owner.domain.live() && !active && !fresh.mappings);
    }
#endif
    assert(!active);

    for (unsigned phase = 0; phase < 3; ++phase) {
        for (Fault f : {Query, Shift, Short, Long, Offset, Zero, Overflow, Split, Sync}) {
            state = {};
            std::memset(caller, 0x3d, bytes);
            assert(mapCallback(&h, caller, &addr, bytes, 2) == MLAN_STATUS_SUCCESS);
            assert(addr && h.mappings && !h.reusableRxCount);
            std::memset(h.mappings->bytes, 0xab, bytes);
            if (!phase) {
                assert(receiveCallback(&h, caller, addr, bytes, 2) == MLAN_STATUS_SUCCESS);
                assert(h.reusableRxCount == 1 && !h.mappings);
                std::memset(caller, 0x3d, bytes);
                state = {f == Sync ? Upper : f, 1};
                assert(mapCallback(&h, caller, &addr, bytes, 2) == MLAN_STATUS_FAILURE);
                assert(!addr);
            } else {
                state = {f, phase};
                auto *original = h.mappings;
                assert(receiveCallback(&h, caller, addr, bytes, 2) == MLAN_STATUS_FAILURE);
                assert(h.mappings == original && !h.reusableRxCount);
                const unsigned syncs = state.inputs;
                assert(unmapCallback(&h, caller, addr, bytes, 2) == MLAN_STATUS_SUCCESS);
                assert(syncs == state.inputs);
            }
            for (auto byte : caller) assert(byte == 0x3d);
            assert(!active && !h.mappings && !h.reusableRxCount);
        }
    }
}

void directions() {
    std::mutex lock;
    Context h{};
    h.mappingLock = &lock;
    uint8_t caller[bytes]{};
    t_u64 addr = 1;
    state = {};
    for (unsigned d = 0; d < 3; ++d) {
        std::memset(caller, 0x45, bytes);
        assert(mapCallback(&h, caller, &addr, bytes, d) == MLAN_STATUS_SUCCESS);
        DmaMapping *m = h.mappings;
        assert(m && m->caller == caller && m->address == addr);
        if (d != 2) assert(!std::memcmp(m->bytes, caller, bytes));
        std::memset(m->bytes, 0xaf, bytes);
        assert(unmapCallback(&h, caller, addr, bytes, (d + 1) % 3) == MLAN_STATUS_FAILURE);
        assert(unmapCallback(&h, caller, addr, bytes - 1, d) == MLAN_STATUS_FAILURE);
        assert(unmapCallback(&h, caller, addr + 256, bytes, d) == MLAN_STATUS_FAILURE);
        assert(unmapCallback(&h, caller + 1, addr, bytes, d) == MLAN_STATUS_FAILURE);
        assert(freeDmaCallback(&h, bytes, caller, addr) == MLAN_STATUS_FAILURE);
        assert(receiveCallback(&h, caller, addr, bytes, (d + 1) % 3) == MLAN_STATUS_FAILURE);
        assert(receiveCallback(&h, caller, addr + 256, bytes, d) == MLAN_STATUS_FAILURE);
        assert(receiveCallback(&h, caller, addr, bytes - 1, d) == MLAN_STATUS_FAILURE);
        assert(receiveCallback(&h, caller + 1, addr, bytes, d) == MLAN_STATUS_FAILURE);
        assert(m == h.mappings);
        for (auto byte : caller) assert(byte == 0x45);
        auto complete = d == 2 ? receiveCallback : unmapCallback;
        assert(complete(&h, caller, addr, bytes, d) == MLAN_STATUS_SUCCESS);
        for (auto byte : caller) assert(byte == (d == 1 ? 0x45 : 0xaf));
        assert(unmapCallback(&h, caller, addr, bytes, d) == MLAN_STATUS_FAILURE);
        assert(!h.mappings);
    }
    releaseCachedRxMappings(&h);
    assert(!active);

    uint8_t *owned = nullptr;
    assert(allocDmaCallback(&h, bytes, &owned, &addr) == MLAN_STATUS_SUCCESS);
    assert(owned && h.mappings && h.mappings->bytes == owned && addr);
    assert(unmapCallback(&h, owned, addr, bytes, 0) == MLAN_STATUS_FAILURE);
    for (unsigned dir = 0; dir < 3; ++dir) {
        auto mode = static_cast<moal_dma_sync_direction_t>(dir);
        assert((syncToCpuCallback(&h, bytes, addr, mode) == MLAN_STATUS_SUCCESS) == (dir != 1));
        assert((syncToDeviceCallback(&h, bytes - 1, addr, mode) == MLAN_STATUS_SUCCESS) == (dir != 2));
    }
    assert(syncToCpuCallback(&h, 0, addr, MOAL_DMA_SYNC_FROM_DEVICE) == MLAN_STATUS_FAILURE);
    assert(syncToCpuCallback(&h, bytes + 1, addr, MOAL_DMA_SYNC_FROM_DEVICE) == MLAN_STATUS_FAILURE);
    assert(freeDmaCallback(&h, bytes, owned, addr) == MLAN_STATUS_SUCCESS);
    assert(!active);
    for (unsigned q : {1u, 2u}) {
        state = {};
        assert(mapCallback(&h, caller, &addr, bytes, 2) == MLAN_STATUS_SUCCESS);
        std::memset(h.mappings->bytes, 0x11, bytes);
        std::memset(caller, 0xfe, bytes);
        state = {Shift, q};
        assert(syncToCpuCallback(&h, bytes, addr, MOAL_DMA_SYNC_FROM_DEVICE) == MLAN_STATUS_FAILURE);
        for (auto byte : caller) assert(byte == 0xfe);
        state = {};
        assert(syncToDeviceCallback(&h, bytes, addr, MOAL_DMA_SYNC_TO_DEVICE) == MLAN_STATUS_FAILURE);
        assert(syncToCpuCallback(&h, bytes - 1, addr, MOAL_DMA_SYNC_FROM_DEVICE) == MLAN_STATUS_SUCCESS);
        assert(caller[0] == 0x11 && caller[bytes - 1] == 0xfe);
        assert(unmapCallback(&h, caller, addr, bytes, 2) == MLAN_STATUS_SUCCESS);
        releaseCachedRxMappings(&h);
        assert(!active);
    }
    h.shuttingDown = true;
    owned = caller;
    assert(allocDmaCallback(&h, bytes, &owned, &addr) == MLAN_STATUS_FAILURE && !addr && !owned);
    assert(mapCallback(&h, caller, &addr, bytes, 1) == MLAN_STATUS_FAILURE && !addr);
}

void pool() {
    std::mutex lock;
    Context h{};
    h.mappingLock = &lock;
    constexpr unsigned slots = 129;
    std::vector<t_u8> data(slots * bytes);
    t_u64 addr[slots]{};
    state = {};
    for (unsigned i = 0; i < slots; ++i)
        assert(!mapCallback(&h, &data[i * bytes], &addr[i], bytes, 2));
    for (unsigned i = 0; i < slots; ++i)
        assert(!receiveCallback(&h, &data[i * bytes], addr[i], bytes, 2));
    assert(!h.mappings && h.reusableRxCount == 128 && h.rxMappingsCreated == slots);
    auto cycle = [&h]() {
        t_u8 local[bytes];
        for (unsigned i = 0; i < 1024; ++i) {
            t_u64 token = 0;
            assert(!mapCallback(&h, local, &token, bytes, 2));
            assert(token && !receiveCallback(&h, local, token, bytes, 2));
        }
    };
    std::thread first(cycle), second(cycle), third(cycle);
    cycle();
    first.join();
    second.join();
    third.join();
    assert(!h.mappings && h.reusableRxHits == 4096 && h.rxMappingsCreated == slots);
    assert(h.reusableRxCount == 128);
    releaseCachedRxMappings(&h);
    assert(!h.reusableRxMappings && !h.reusableRxCount && !active);
}
}

int main() {
    failures();
    directions();
    pool();
    std::puts("Station spans: firmware, 25 send and 27 receive faults, 4096 concurrent pool reuses. Host only.");
}
#endif
