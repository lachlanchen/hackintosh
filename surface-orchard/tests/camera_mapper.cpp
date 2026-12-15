// SPDX-License-Identifier: GPL-2.0-only
#include "CameraMapper.hpp"
#include "CameraRing.hpp"
#include "camera_mapper_fixture.hpp"
#include <algorithm>
#include <cstdio>
#include <random>
#include <vector>

using namespace orchard::cio2;
using camera_mock::io;

static Result attempt(unsigned fault,unsigned at=1,unsigned reject=0) {
    IOMapper system,mapper;
    IOPCIDevice pci;
    IOService client;
    IOMapper::gSystem=&system;
    client.provider=&pci;
    pci.client=&client;
    pci.parent=&mapper;
    mapper.number=2;
    pci.vendor=0x9d328086;
    pci.subsystem=0x72708086;
    pci.revision=0x04800001;
    pci.command=0x402;
    pci.bus=0;
    pci.slot=20;
    pci.fn=3;
    io={&mapper,&pci,fault,at};
    switch (reject) {
        case 0:break;
        case 1:pci.epoch=0;break;
        case 2:IOMapper::gSystem=nullptr;break;
        case 3:IOMapper::gSystem=reinterpret_cast<IOMapper *>(1);break;
        case 4:IOMapper::gSystem=&mapper;break;
        case 5:pci.client=nullptr;break;
        case 6:pci.active=false;break;
        case 7:client.active=false;break;
        case 8:client.provider=nullptr;break;
        case 9:client.requested=false;break;
        case 10:pci.parent=nullptr;break;
        case 11:pci.parent=&client;break;
        case 12:mapper.dedicated=false;break;
        case 13:mapper.active=false;break;
        case 14:mapper.number=pci.number;break;
        case 15:mapper.number=0;break;
        case 16:pci.number=0;break;
        case 17:mapper.page=16384;break;
        case 18:++pci.bus;break;
        case 19:++pci.slot;break;
        case 20:++pci.fn;break;
        case 21:++pci.vendor;break;
        case 22:++pci.subsystem;break;
        case 23:++pci.revision;break;
        case 24:pci.command|=4;break;
        case 25:pci.command=0xffff;break;
        case 26:pci.change=1;break;
        case 27:pci.lose=2;break;
        case 28:pci.replace=2;break;
        case 29:pci.pm=false;break;
        case 30:pci.power=3;break;
        case 31:pci.capability=0x42;break;
        case 32:pci.capability=0xfc;break;
        default:assert(false);
    }
    const auto result=checkMaps(pci,client,pci.epoch);
    assert(!io.bytes && !io.buffers && !io.commands && !io.prepared && !mapper.refs);
    assert(!pci.enable && !pci.disable && !pci.memoryWrites && !pci.opens && !pci.closes);
    IOMapper::gSystem=nullptr;
    io.device=nullptr;
    io.mapper=nullptr;
    if (reject) assert(!io.attempts && !io.sessions);
    return result;
}

int main() {
    assert(attempt(0)==Result::passed);
    assert(io.sessions==5 && io.attempts==123 && io.pages==18233 && io.walks==3*io.pages &&
           io.out==123 && io.in==123 && io.completed==123 && io.cleared==123);
    for (unsigned i=1;i<=32;++i) assert(attempt(0,1,i)!=Result::passed);
    for (unsigned i=1;i<=123;++i) {
        assert(attempt(2,i)==Result::allocation && io.attempts==i);
        assert(io.completed==i-1 && io.cleared==i-1);
    }
    for (unsigned fault=1;fault<=33;++fault) {
        const unsigned at=fault>=19 ? 19 : 4;
        const auto result=attempt(fault,at);
        if (fault==1) assert(result==Result::memory);
        else if (fault<=17) assert(result==Result::allocation);
        else if (fault==18 || fault==30 || fault==31) assert(result==Result::layout);
        else if (fault<=22) assert(result==Result::sync);
        else if (fault<=29) {
            assert(result==Result::binding);
            assert(fault==28 ? (io.out==19 && io.in==1) : (io.out==1 && !io.in));
        }
        else assert(result==Result::release);
    }
    assert(attempt(34,19)==Result::binding && io.out==1 && !io.in);
    for (unsigned last:{38u,57u,72u,123u}) {
        assert(attempt(20,last)==Result::sync && io.attempts==last);
        assert(attempt(31,last)==Result::layout && io.attempts==last);
        assert(attempt(32,last)==Result::release && io.attempts==last);
    }
    std::mt19937 rng(8897);
    for (unsigned size:{1u,2u,3u,31u,597u,795u,1211u,3131u,maxPages}) {
        std::vector<uint32_t> keys(size);
        for (unsigned i=0;i<size;++i) keys[i]=i*2+1;
        std::shuffle(keys.begin(),keys.end(),rng);
        assert(distinct(keys.data(),size) && std::is_sorted(keys.begin(),keys.end()));
        if (size<2) continue;
        for (unsigned i=0;i<32;++i) {
            auto trial=keys;
            std::shuffle(trial.begin(),trial.end(),rng);
            trial.back()=trial[rng()%(size-1)];
            assert(!distinct(trial.data(),size));
        }
    }
    puts("CIO2: 5 layouts, 123 buffers, 18,233 pages, 54,699 segment checks.");
    puts("32 binding refusals, every allocation failure, 46 lifecycle and table failures. No hardware access.");
}
