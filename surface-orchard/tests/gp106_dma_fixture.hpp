#pragma once
#ifdef KERNEL
#error "The host fixture must never be present on the kernel include path"
#endif
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "gp106_probe_fixture.hpp"
#if defined(ORCHARD_ROUTE_PROBE) || defined(ORCHARD_HOST_SURVEY)
#include "../gpu/gp106/CopyTrial.hpp"
#endif

using UInt64=uint64_t;
using UInt32=uint32_t;
using IOReturn=int;
enum { kIOReturnBusy=kIOReturnSuccess+1, kIOReturnNotReady, kIOReturnBadArgument,
       kIOReturnNoMemory, kIOReturnNotAligned, kIOReturnIOError, kIOReturnNoResources };
enum { kIODirectionIn=1, kIODirectionOut=2, kIODirectionInOut=3,
       kIODMACommandOutputHost64=4 };
namespace fixture {
// Emulate the GP106 channel control strobes becoming bit 0 on readback.
inline void drainChannel(uint32_t &value) {
    switch (value&0xc00u) {
    case 0x400u: value=(value&~0x400u)|1u; break;
    case 0x800u: value&=~0x801u; break;
    }
}
struct Mapping {
    uint8_t *bytes=nullptr;
    uint64_t first=0x100000000ull;
    IOMapper *mapper=nullptr;
    int allocations=0, commands=0, releases=0, detaches=0, reads=0;
    int walks=0, shiftSegment=-1, writes=0, failWrite=-1;
    int badSegment=-1, duplicateSegment=-1, failRead=-1, changeRead=-1;
    unsigned changeOffset=0;
    bool failPublish=false, failComplete=false, failDetach=false, failReference=false;
    bool failBuffer=false, failCommand=false, failAttach=false;
    bool buffered=false;
    uint8_t *shadow=nullptr;
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_ACR_DMA) || defined(ORCHARD_QUEUE_WINDOW)
    unsigned bufferRequests=0;
#ifdef ORCHARD_COLD_JOB
    void *redirect=nullptr;
    unsigned after=0,views=0;
#endif
    uint64_t physical=0;
    int shortPage=-1,splitPage=-1,badCpu=-1,sameHost=-1,movePage=-1;
    uint64_t cpuPage(unsigned i) const {
        return (physical ? physical : first+0x800000000ull)+4096ull*(int(i)==sameHost ? 0 : i)+
            (int(i)==movePage ? 0x20000000ull : 0);
    }
#endif
    uint8_t *deviceBytes() const { return buffered ? shadow : bytes; }
};
struct Bus : Mapping {
    Mapping fifo{nullptr,0x104000000ull};
#if defined(ORCHARD_ACR_DMA) || defined(ORCHARD_QUEUE_WINDOW)
    Mapping boot{nullptr,0x10c000000ull};
    Mapping scratch{};
    size_t scratchBytes=0;
#endif
#ifdef ORCHARD_COPY_CARD
    Mapping controls{nullptr,0x108000000ull};
#endif
};
inline Bus bus;
inline Mapping &mapping(size_t n) {
#if defined(ORCHARD_ACR_DMA) || defined(ORCHARD_QUEUE_WINDOW)
    if (n==6*4096) return bus.boot;
#ifdef ORCHARD_QUEUE_WINDOW
    if (n>13*4096) return bus.scratch;
#endif
    if (n && n==bus.scratchBytes) return bus.scratch;
#endif
#if defined(ORCHARD_ROUTE_PROBE) || defined(ORCHARD_HOST_SURVEY)
    using namespace orchard::pascal::copy;
    if (n==sizeof(Data) || n==sizeof(Trial)) return bus;
#ifdef ORCHARD_COPY_CARD
    if (n==4096*3) return bus.controls;
#endif
#endif
    assert(n==4096 || n==4096*13);
    return n==4096 ? bus.fifo : static_cast<Mapping &>(bus);
}
}
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_ACR_DMA) || defined(ORCHARD_QUEUE_WINDOW)
inline uint64_t IOMapper::mapToPhysicalAddress(uint64_t address) {
    auto &b=fixture::bus;
    struct Span { const fixture::Mapping &mapping; unsigned pages; };
#if defined(ORCHARD_ACR_DMA) || defined(ORCHARD_QUEUE_WINDOW)
    const Span spans[]={{b,13},{b.fifo,1},{b.boot,6}};
#else
    const Span spans[]={{b,9},{b.controls,3}};
#endif
    for (auto &span : spans) {
        const auto &m=span.mapping;
        if (!m.bytes || m.mapper!=this || address<m.first) continue;
        const auto off=address-m.first;
        if (off/8192>=span.pages || off%8192>=4096) continue;
        const auto i=unsigned(off/8192);
        return m.cpuPage(i)+off%4096+(m.buffered ? 0x10000000ull : 0)+
            (m.splitPage==int(i) && off%4096==4095 ? 1 : 0);
    }
    return 0;
}
#endif
inline void *IOMalloc(size_t size) {
    auto &b=fixture::mapping(size);
    if (b.failReference) return nullptr;
    ++b.allocations;
    return std::malloc(size);
}
inline void IOFree(void *p,size_t size) {
    for (size_t i=0;i<size;++i) assert(static_cast<uint8_t *>(p)[i]==0);
    --fixture::mapping(size).allocations;
    std::free(p);
}
inline uint32_t OSReadLittleInt32(const void *data,size_t offset) {
    uint32_t word;
    std::memcpy(&word,static_cast<const uint8_t *>(data)+offset,4);
    return word;
}
class IOBufferMemoryDescriptor {
public:
    size_t size;
    static IOBufferMemoryDescriptor *inTaskWithOptions(int owner,int access,size_t n,size_t align) {
        auto &b=fixture::mapping(n);
        assert(!b.bytes && owner==kernel_task && access==kIODirectionInOut && align==4096);
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_ACR_DMA) || defined(ORCHARD_QUEUE_WINDOW)
        ++b.bufferRequests;
#endif
        if (b.failBuffer) return nullptr;
        b.bytes=static_cast<uint8_t *>(std::aligned_alloc(align,n));
        assert(b.bytes);
        std::memset(b.bytes,0,n);
        if (b.buffered) b.shadow=static_cast<uint8_t *>(std::calloc(1,n));
        return new IOBufferMemoryDescriptor{n};
    }
    void *getBytesNoCopy() {
        auto &b=fixture::mapping(size);
#ifdef ORCHARD_COLD_JOB
        if (b.redirect && ++b.views>b.after) return b.redirect;
#endif
        return b.bytes;
    }
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_ACR_DMA) || defined(ORCHARD_QUEUE_WINDOW)
    uint64_t getPhysicalSegment(uint64_t off,IOByteCount *span,unsigned opts) {
        auto &b=fixture::mapping(size);
        assert(opts==kIOMemoryMapperNone && span && off<size && !(off%4096));
        const auto i=unsigned(off/4096);
        *span=b.shortPage==int(i) ? 4095 : 4096;
        return b.cpuPage(i)+(b.badCpu==int(i) ? 4096 : 0);
    }
#endif
    size_t getLength() { return size; }
    void release() {
        auto &b=fixture::mapping(size);
        assert(b.commands==0);
        std::free(b.bytes);
        std::free(b.shadow);
        b.bytes=nullptr;
        b.shadow=nullptr;
        delete this;
    }
};
class IODMACommand {
public:
    enum { kMapped=1 };
    struct Segment64 { UInt64 fIOVMAddr, fLength; };
    fixture::Mapping *mapping=nullptr;
    IOBufferMemoryDescriptor *buffer=nullptr;
    bool active=false;
    static IODMACommand *withSpecification(int format,int bits,size_t span,int mode,
                                           size_t extent,size_t alignment,IOMapper *mapper) {
        int expectedBits=47;
#ifdef ORCHARD_COPY_CARD
        if (extent==4096*3) expectedBits=40;
        if (extent==4096*9 && fixture::bus.controls.commands) expectedBits=40;
#endif
        assert(format==kIODMACommandOutputHost64 && bits==expectedBits &&
               span==4096 && mode==kMapped);
        auto &b=fixture::mapping(extent);
        assert(alignment==4096 && mapper && !b.commands);
        if (b.failCommand) return nullptr;
        ++b.commands;
        b.mapper=mapper;
        return new IODMACommand{&b};
    }
    IOReturn setMemoryDescriptor(IOBufferMemoryDescriptor *p) {
        assert(!buffer && !active && mapping==&fixture::mapping(p->size));
        if (mapping->failAttach) return kIOReturnIOError;
        buffer=p;
        if (mapping->buffered) std::memcpy(mapping->shadow,mapping->bytes,p->size);
        active=true;
        return kIOReturnSuccess;
    }
    IOBufferMemoryDescriptor *getMemoryDescriptor() { return buffer; }
    IOReturn gen64IOVMSegments(UInt64 *offset,Segment64 *segments,UInt32 *n) {
        assert(active && *n==1 && *offset<buffer->size);
        if (!*offset) ++mapping->walks;
        if (mapping->badSegment==int(*offset/4096)) return kIOReturnNotAligned;
        segments[0]={mapping->first+2*(*offset),4096};
        if (mapping->duplicateSegment==int(*offset/4096)) segments[0].fIOVMAddr=mapping->first;
        if (mapping->walks>1 && mapping->shiftSegment==int(*offset/4096)) segments[0].fIOVMAddr+=4096;
        *offset+=4096;
        return kIOReturnSuccess;
    }
    IOReturn synchronize(int direction) {
        assert(active);
        auto &b=*mapping;
        if (direction==kIODirectionOut) {
            ++b.writes;
            if (b.failPublish || b.failWrite==b.writes) return kIOReturnIOError;
            if (b.buffered) std::memcpy(b.shadow,b.bytes,buffer->size);
            return kIOReturnSuccess;
        }
        assert(direction==kIODirectionIn);
        ++b.reads;
        if (b.buffered) std::memcpy(b.bytes,b.shadow,buffer->size);
        if (b.reads==b.changeRead) {
            assert(b.changeOffset<buffer->size);
            b.bytes[b.changeOffset]^=1;
        }
        return b.reads==b.failRead ? kIOReturnIOError : kIOReturnSuccess;
    }
    IOReturn complete() {
        assert(active);
        active=false;
        ++mapping->releases;
        return mapping->failComplete ? kIOReturnNoResources : kIOReturnSuccess;
    }
    IOReturn clearMemoryDescriptor(bool=true) {
        assert(!active && buffer);
        buffer=nullptr;
        ++mapping->detaches;
        return mapping->failDetach ? kIOReturnBusy : kIOReturnSuccess;
    }
    void release() {
        assert(!active && !buffer);
        --mapping->commands;
        delete this;
    }
};
