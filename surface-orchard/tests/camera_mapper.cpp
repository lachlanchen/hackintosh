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
#ifdef ORCHARD_DOMAIN_LEASE
    if (reject==15) assert(io.attempts==123 && io.sessions==5);
    else
#endif
    if (reject) assert(!io.attempts && !io.sessions);
    return result;
}

#ifdef ORCHARD_MAPPED_VIDEO
static void capture(const Mode &m,unsigned fault) {
    IOMapper system,mapper;
    IOPCIDevice pci;
    IOService client;
    IOMapper::gSystem=&system;
    client.provider=&pci;
    pci.client=&client;
    pci.parent=&mapper;
#ifdef ORCHARD_DOMAIN_LEASE
    mapper.number=0;
#else
    mapper.number=2;
#endif
    pci.vendor=0x9d328086;
    pci.subsystem=0x72708086;
    pci.revision=0x04800001;
    pci.command=0x402;
    pci.bus=0;
    pci.slot=20;
    pci.fn=3;
    io={&mapper,&pci};
    oc_cio2 ring{};
    oc_dev dev{};
    dev.pci=&pci;
    assert(oc_bus_master(&dev,true) && !activeCapture(dev));
    if (fault==1) pci.parent=nullptr;
    if (fault==2) pci.command=2;
    if (fault==3) IOMapper::gSystem=&mapper;
    if (fault==4) client.requested=false;
    if (fault==5) pci.epoch=0;
    if (fault==6) pci.power=3;
    if (fault==7) mapper.dedicated=false;
    if (fault==8) io.fault=1;
    const bool opened=bindCapture(dev,ring,client,pci.epoch);
    assert(opened==(!fault || fault>8));
    if (opened) {
        assert(!bindCapture(dev,ring,client,pci.epoch) && !activeCapture(dev));
        if (fault==9) { io.fault=2; io.at=4; }
        if (fault==10) { io.fault=18; io.at=4; }
        int rc=oc_cio2_setup(&ring,&dev,m.port,m.lanes,m.hz,m.width,m.height,m.slots);
        assert((rc==0)==(fault!=9));
        if (!rc) {
            if (fault==11) ring.fbpt.va[97]^=1;
            if (fault==12) ++ring.width;
            if (fault==13) ++pci.epoch;
            if (fault==14) pci.parent=nullptr;
            if (fault==15) ++ring.lop[0][0].pa[0];
            if (fault==16) ring.buf[0].memory=nullptr;
            if (fault==17) { io.fault=19; io.at=io.attempts; }
            if (fault==18) { io.fault=21; io.at=io.attempts; }
            if (fault==19) { io.fault=30; io.at=io.attempts; }
            const bool run=!fault || fault>=20;
            assert((oc_bus_master(&dev,true)==0)==run && activeCapture(dev)==run);
            assert(oc_bus_master(&dev,true) && pci.enable==unsigned(run));
            if (run) {
                assert(io.walks==2*io.pages && io.out==io.attempts);
                const auto before=io.buffers;
                assert(oc_dma_free(&dev,&ring.fbpt) && io.buffers==before);
                if (fault==20) ++pci.epoch;
                if (fault==21) pci.parent=nullptr;
                if (fault==22) ++mapper.number;
                assert(activeCapture(dev)==(!fault || fault>=23));
                assert(!oc_bus_master(&dev,false) && pci.command==0x402 && pci.disable==1);
                dev.master=false;
                assert(oc_bus_master(&dev,true) && !activeCapture(dev));
                if (fault==23) { io.fault=32; io.at=io.attempts; }
                if (fault==24) { io.fault=33; io.at=io.attempts; }
            }
            oc_cio2_release(&ring);
        }
        assert(releaseCapture(dev)==(fault!=13 && fault!=14 && fault<20));
    }
    assert(!dev.mapping && !io.bytes && !io.buffers && !io.commands && !io.prepared &&
           !mapper.refs && !pci.memoryWrites && pci.enable==pci.disable);
    IOMapper::gSystem=nullptr;
    io={};
}
#endif

int main() {
    assert(attempt(0)==Result::passed);
    assert(io.sessions==5 && io.attempts==123 && io.pages==18233 && io.walks==3*io.pages &&
           io.out==123 && io.in==123 && io.completed==123 && io.cleared==123);
    for (unsigned i=1;i<=32;++i) {
#ifdef ORCHARD_DOMAIN_LEASE
        if (i==15) { assert(attempt(0,1,i)==Result::passed); continue; }
#endif
        assert(attempt(0,1,i)!=Result::passed);
    }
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
#ifdef ORCHARD_DOMAIN_LEASE
    puts("Retained private mapper accepted, 31 binding refusals. No hardware access.");
#else
    puts("32 binding refusals, every allocation failure, 46 lifecycle and table failures. No hardware access.");
#endif
#ifdef ORCHARD_MAPPED_VIDEO
    for (const auto &m:modes) capture(m,0);
    for (unsigned i=1;i<=24;++i) capture(modes[3],i);
    puts("Mapped capture: 5 layouts, 24 injected failures, simulated PCI only.");
#endif
}
