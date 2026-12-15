// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "radio_mapper_fixture.hpp"
#include <cstdlib>

enum { kIODirectionIn=1, kIODirectionInOut=3 };
namespace camera_mock {
struct State {
    IOMapper *mapper=nullptr;
    IOPCIDevice *device=nullptr;
    unsigned fault=0,at=1,attempts=0,sessions=0,bytes=0,buffers=0,commands=0,prepared=0;
    unsigned pages=0,walks=0,out=0,in=0,completed=0,cleared=0;
    uint8_t *first=nullptr;
    bool trip(unsigned code) const { return attempts==at && fault==code; }
};
inline State io;
}
inline void *IOMalloc(size_t n) {
    using namespace camera_mock;
    assert(!io.bytes && !io.buffers && !io.commands && !io.prepared && io.mapper->refs==1);
    if (io.fault==1) return nullptr;
    ++io.sessions;
    io.bytes=unsigned(n);
    io.first=nullptr;
    return std::malloc(n);
}
inline void IOFree(void *p,size_t n) {
    using namespace camera_mock;
    assert(p && n==io.bytes && !io.buffers && !io.commands && !io.prepared && io.mapper->refs==1);
    io.bytes=0;
    std::free(p);
}
class IOBufferMemoryDescriptor {
    uint8_t *data=nullptr;
public:
    unsigned bytes=0,index=0,offset=0;
    static IOBufferMemoryDescriptor *inTaskWithOptions(unsigned task,unsigned direction,
                                                      unsigned length,unsigned alignment) {
        using namespace camera_mock;
        assert(task==kernel_task && direction==3 && alignment==4096 && length &&
               !(length&4095) && length<=2*1024*1024 && io.bytes && io.mapper->refs==1);
        ++io.attempts;
        if (io.trip(2)) return nullptr;
        auto b=new IOBufferMemoryDescriptor;
        void *address=nullptr;
        assert(!posix_memalign(&address,4096,length));
        b->data=static_cast<uint8_t *>(address);
        if (!io.first) io.first=b->data;
        b->bytes=length;
        b->index=io.attempts;
        b->offset=io.pages;
        io.pages+=length/4096;
        ++io.buffers;
        return b;
    }
    unsigned getLength() { return bytes-camera_mock::io.trip(3); }
    uint8_t *getBytesNoCopy() {
        using namespace camera_mock;
        if (io.trip(4)) return nullptr;
        if (io.trip(5)) return data+1;
        return io.trip(6) ? io.first : data;
    }
    void release() {
        using namespace camera_mock;
        assert(io.buffers && io.buffers>io.commands && io.mapper->refs==1);
        --io.buffers;
        std::free(data);
        delete this;
    }
};

class IODMACommand {
    IOBufferMemoryDescriptor *buffer=nullptr;
    unsigned length=0,syncs=0;
    bool prepared=false;
public:
    enum { kMapped=3 };
    struct Segment64 { uint64_t fIOVMAddr, fLength; };
    static IODMACommand *withSpecification(unsigned host,unsigned bits,unsigned segment,unsigned flags,
                                            unsigned transfer,unsigned alignment,IOMapper *mapper) {
        using namespace camera_mock;
        assert(host==kIODMACommandOutputHost64 && bits==39 && segment==4096 && flags==kMapped &&
            transfer && !(transfer&4095) && alignment==4096 && mapper==io.mapper &&
            mapper!=IOMapper::gSystem && mapper->refs==1 && io.commands+1==io.buffers);
        if (io.trip(7)) return nullptr;
        auto cmd=new IODMACommand;
        ++io.commands;
        cmd->length=transfer;
        return cmd;
    }
    int setMemoryDescriptor(IOBufferMemoryDescriptor *b,bool prepare) {
        using namespace camera_mock;
        assert(!buffer && !prepared && b && prepare && length==b->bytes);
        if (io.trip(8)) return -1;
        buffer=b;
        if (io.trip(9)) return -1;
        prepared=true;
        ++io.prepared;
        return 0;
    }
    const IOBufferMemoryDescriptor *getMemoryDescriptor() const {
        return prepared && camera_mock::io.trip(10) ? nullptr : buffer;
    }
    int gen64IOVMSegments(UInt64 *pos,Segment64 *s,UInt32 *n) {
        using namespace camera_mock;
        assert(prepared && *n==1 && *pos<length && !(*pos&4095));
        const unsigned page=unsigned(*pos/4096);
        const uint64_t p=buffer->offset+page;
        *s={(0x7ffffffull-((p*7919u)&0x3ffffffu))*4096,4096};
        *pos+=4096;
        ++io.walks;
        if (io.trip(11)) return -1;
        if (io.trip(12)) *n=2;
        if (io.trip(13)) --s->fLength;
        if (io.trip(14)) --*pos;
        if (io.trip(15)) s->fIOVMAddr=0;
        if (io.trip(16)) ++s->fIOVMAddr;
        if (io.trip(17)) s->fIOVMAddr=1ull<<39;
        if (io.trip(18)) s->fIOVMAddr=(1ull<<39)-4096;
        if (io.trip(19) && syncs==1) s->fIOVMAddr-=4096;
        if (io.trip(20) && syncs==2) s->fIOVMAddr-=4096;
        return 0;
    }
    int synchronize(unsigned direction) {
        using namespace camera_mock;
        assert(prepared && syncs<2 && direction==(!syncs ? 2u : 1u));
        ++syncs;
        ++(direction==2 ? io.out : io.in);
        if (io.trip(21) || (io.trip(22) && syncs==2)) return -1;
        if (io.trip(23)) ++io.device->epoch;
        if (io.trip(24)) io.device->parent=nullptr;
        if (io.trip(25)) io.mapper->active=false;
        if (io.trip(26)) io.device->command|=4;
        if (io.trip(27)) io.device->client=nullptr;
        if (io.trip(28) && syncs==2) io.mapper->number++;
        if (io.trip(29)) IOMapper::gSystem=io.mapper;
        if (io.trip(30)) io.first[4095]^=1;
        if (io.trip(31) && buffer->index==io.at) buffer->getBytesNoCopy()[length-1]^=1;
        if (io.trip(34)) io.device->power=3;
        return 0;
    }
    int complete() {
        using namespace camera_mock;
        assert(prepared && io.prepared);
        --io.prepared;
        ++io.completed;
        prepared=false;
        return io.trip(32) ? -1 : 0;
    }
    int clearMemoryDescriptor(bool automatically) {
        using namespace camera_mock;
        assert(!automatically && !prepared && buffer);
        buffer=nullptr;
        ++io.cleared;
        return io.trip(33) ? -1 : 0;
    }
    void release() {
        using namespace camera_mock;
        assert(!buffer && !prepared && io.commands && io.mapper->refs==1);
        --io.commands;
        delete this;
    }
};
