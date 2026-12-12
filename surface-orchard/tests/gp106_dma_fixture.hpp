#pragma once
#ifdef KERNEL
#error "The host fixture must never be present on the kernel include path"
#endif
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>

using UInt64=uint64_t;
using UInt32=uint32_t;
using IOReturn=int;
enum { kIOReturnSuccess, kIOReturnBusy, kIOReturnNotReady, kIOReturnBadArgument,
       kIOReturnNoMemory, kIOReturnNotAligned, kIOReturnIOError, kIOReturnNoResources };
enum { kIODirectionIn=1, kIODirectionOut=2, kIODirectionInOut=3,
       kIODMACommandOutputHost64=4, kernel_task=5 };
class IOMapper {};
namespace fixture {
struct Bus {
    uint8_t *bytes=nullptr;
    int allocations=0, commands=0, releases=0, detaches=0, reads=0;
    int badSegment=-1, failRead=-1, changeRead=-1;
    unsigned changeOffset=0;
    bool failPublish=false, failComplete=false, failDetach=false, failReference=false;
};
inline Bus bus;
}
inline void *IOMalloc(size_t size) {
    if (fixture::bus.failReference) return nullptr;
    ++fixture::bus.allocations;
    return std::malloc(size);
}
inline void IOFree(void *p,size_t size) {
    for (size_t i=0;i<size;++i) assert(static_cast<uint8_t *>(p)[i]==0);
    --fixture::bus.allocations;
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
        assert(!fixture::bus.bytes && owner==kernel_task && access==kIODirectionInOut && align==4096);
        fixture::bus.bytes=static_cast<uint8_t *>(std::calloc(1,n));
        return new IOBufferMemoryDescriptor{n};
    }
    void *getBytesNoCopy() { return fixture::bus.bytes; }
    size_t getLength() { return size; }
    void release() {
        assert(fixture::bus.commands==0);
        std::free(fixture::bus.bytes);
        fixture::bus.bytes=nullptr;
        delete this;
    }
};
class IODMACommand {
public:
    enum { kMapped=1 };
    struct Segment64 { UInt64 fIOVMAddr, fLength; };
    IOBufferMemoryDescriptor *buffer=nullptr;
    bool active=false;
    static IODMACommand *withSpecification(int format,int bits,size_t span,int mode,
                                           size_t extent,size_t alignment,IOMapper *mapper) {
        assert(format==kIODMACommandOutputHost64 && bits==47 && span==4096 && mode==kMapped);
        assert(extent==4096*13 && alignment==4096 && mapper);
        ++fixture::bus.commands;
        return new IODMACommand;
    }
    IOReturn setMemoryDescriptor(IOBufferMemoryDescriptor *p) {
        assert(!buffer && !active);
        buffer=p;
        active=true;
        return kIOReturnSuccess;
    }
    IOBufferMemoryDescriptor *getMemoryDescriptor() { return buffer; }
    IOReturn gen64IOVMSegments(UInt64 *offset,Segment64 *segments,UInt32 *n) {
        assert(active && *n==1 && *offset<buffer->size);
        if (fixture::bus.badSegment==int(*offset/4096)) return kIOReturnNotAligned;
        segments[0]={0x100000000ull+2*(*offset),4096};
        *offset+=4096;
        return kIOReturnSuccess;
    }
    IOReturn synchronize(int direction) {
        assert(active);
        auto &b=fixture::bus;
        if (direction==kIODirectionOut) return b.failPublish ? kIOReturnIOError : kIOReturnSuccess;
        assert(direction==kIODirectionIn);
        ++b.reads;
        if (b.reads==b.changeRead) {
            assert(b.changeOffset<buffer->size);
            b.bytes[b.changeOffset]^=1;
        }
        return b.reads==b.failRead ? kIOReturnIOError : kIOReturnSuccess;
    }
    IOReturn complete() {
        assert(active);
        active=false;
        ++fixture::bus.releases;
        return fixture::bus.failComplete ? kIOReturnNoResources : kIOReturnSuccess;
    }
    IOReturn clearMemoryDescriptor() {
        assert(!active && buffer);
        buffer=nullptr;
        ++fixture::bus.detaches;
        return fixture::bus.failDetach ? kIOReturnBusy : kIOReturnSuccess;
    }
    void release() {
        assert(!active && !buffer);
        --fixture::bus.commands;
        delete this;
    }
};
