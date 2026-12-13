// SPDX-License-Identifier: GPL-2.0-only
// Exercise the kernel's page walk without IOKit or a camera.
#include "InfraredMappings.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

namespace {
struct Memory {
    uint8_t *bytes;
    uint64_t length;
    void *getBytesNoCopy() const { return bytes; }
    uint64_t getLength() const { return length; }
};

enum class Fault { none, sync, status, count, length, address, offset, detached };

struct Command {
    struct Segment64 { uint64_t fIOVMAddr, fLength; };
    Memory *memory;
    const oc_dma *buffer;
    Fault fault;
    unsigned badPage, direction, walked;

    Memory *getMemoryDescriptor() const { return memory; }
    int synchronize(uint32_t dir) {
        direction=dir;
        walked=0;
        return fault==Fault::sync ? -1 : 0;
    }
    int gen64IOVMSegments(uint64_t *offset,Segment64 *s,uint32_t *n) {
        assert(direction && *n==1 && *offset==4096u*walked && walked<buffer->pages);
        *s={buffer->pa[walked],4096};
        *offset+=4096;
        if (walked++==badPage) {
            switch (fault) {
                case Fault::status: return -1;
                case Fault::count: *n=0; break;
                case Fault::length: --s->fLength; break;
                case Fault::address: s->fIOVMAddr+=4096; break;
                case Fault::offset: --*offset; break;
                case Fault::detached: memory=nullptr; break;
                default: break;
            }
        }
        return 0;
    }
};
}

int main() {
    constexpr unsigned total=3+OCIRSlots*99;
    alignas(4096) static uint8_t bytes[total*4096];
    uint64_t addresses[total];
    for (unsigned i=0;i<total;++i) addresses[i]=(1ull<<39)-4096ull*(1+i);
    Memory memory[OCIRAllocations]{};
    Command commands[OCIRAllocations]{};
    oc_dev dev{};
    oc_cio2 ring{};
    ring.dev=&dev;
    ring.port=2;
    ring.lanes=ring.lops=1;
    ring.link_freq=319200000;
    ring.width=OCIRWidth;
    ring.height=OCIRHeight;
    ring.frame_bytes=OCIRBytes;
    ring.bpl=OCIRStride;
    ring.nbuf=OCIRSlots;
    ring.pages=98;
    unsigned start=0;
    for (unsigned i=0;i<OCIRAllocations;++i) {
        auto b=const_cast<oc_dma *>(oc_ir_buffer(&ring,i));
        const bool image=i>=4 && !(i&1);
        b->valid=true;
        b->bytes=image ? OCIRBytes : 4096;
        b->pages=image ? 98 : 1;
        b->va=bytes+start*4096;
        b->pa=addresses+start;
        memory[i]={b->va,b->pages*4096};
        commands[i].memory=&memory[i];
        commands[i].buffer=b;
        b->memory=&memory[i];
        b->command=&commands[i];
        start+=b->pages;
    }
    assert(start==total);
    auto check=[&](unsigned dir) { return orchard::infrared::mapped<Command,Memory>(ring,dir); };
    for (unsigned dir=1;dir<=2;++dir) {
        assert(check(dir));
        for (auto &c:commands) assert(c.direction==dir && c.walked==c.buffer->pages);
    }
    unsigned faults=0;
    for (unsigned i=0;i<OCIRAllocations;++i) {
        auto &cmd=commands[i];
        auto &mem=memory[i];
        --mem.length;
        assert(!check(1));
        ++mem.length;
        ++mem.bytes;
        assert(!check(2));
        --mem.bytes;
        cmd.memory=&memory[(i+1)%OCIRAllocations];
        assert(!check(1));
        cmd.memory=&mem;
        cmd.fault=Fault::sync;
        assert(!check(2));
        faults+=4;
        for (unsigned j=0;j<cmd.buffer->pages;++j) {
            cmd.badPage=j;
            for (auto f:{Fault::status,Fault::count,Fault::length,Fault::address,Fault::offset,Fault::detached}) {
                cmd.fault=f;
                assert(!check(1+(j%2)));
                cmd.memory=&mem;
                ++faults;
            }
        }
        cmd.fault=Fault::none;
        assert(check(1));
    }
    dev.master=true;
    assert(!check(2));
    dev.master=false;
    dev.quarantine=true;
    assert(!check(1));
    assert(faults==4*OCIRAllocations+6*total);
    std::printf("IR mappings: %u allocations, %u pages, %u injected failures rejected. No I/O.\n",
                unsigned(OCIRAllocations),total,faults);
}
