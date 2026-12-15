#pragma once
#ifdef KERNEL
#error "The host fixture must never be present on the kernel include path"
#endif
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "gp106_probe_fixture.hpp"
#ifdef ORCHARD_ROUTE_PROBE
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
    uint8_t *deviceBytes() const { return buffered ? shadow : bytes; }
};
struct Bus : Mapping {
    Mapping fifo{nullptr,0x104000000ull};
};
inline Bus bus;
inline Mapping &mapping(size_t n) {
#ifdef ORCHARD_ROUTE_PROBE
    using namespace orchard::pascal::copy;
    if (n==sizeof(Data) || n==sizeof(Trial)) return bus;
#endif
    assert(n==4096 || n==4096*13);
    return n==4096 ? bus.fifo : static_cast<Mapping &>(bus);
}
}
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
        if (b.failBuffer) return nullptr;
        b.bytes=static_cast<uint8_t *>(std::calloc(1,n));
        if (b.buffered) b.shadow=static_cast<uint8_t *>(std::calloc(1,n));
        return new IOBufferMemoryDescriptor{n};
    }
    void *getBytesNoCopy() { return fixture::mapping(size).bytes; }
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
        assert(format==kIODMACommandOutputHost64 && bits==47 && span==4096 && mode==kMapped);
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
