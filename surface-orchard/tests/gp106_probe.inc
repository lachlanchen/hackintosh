// SPDX-License-Identifier: MIT
// CPU memory substitutes for two borrowed BAR0 pages. Never linked in a kext.
namespace {
struct SimAperture {
    static constexpr uint32_t base=0xe0000000;
    static constexpr unsigned wordIndex=0xce0/4;
    alignas(4096) uint32_t id[1024]{0x136000a1};
    alignas(4096) uint32_t pfb[1024]{};
    uint16_t command=2;
    unsigned calls=0,maps=0,drops=0,bad=0,failAt=0,fault=0,change=0,bit=0;
    bool dropOk=true;

    orchard::Config state(uint64_t generation,uint32_t address) {
        ++calls;
        if (generation!=now.generation || address!=base) return {false,0xffff,-1};
        if (calls==change) {
            if (calls==6) pfb[wordIndex]^=1u<<bit;
            else id[0]^=1u<<bit;
        }
        if (calls==failAt) {
            if (fault==0) return {false,0xffff,-1};
            if (fault==1) return {true,command,3};
            return {true,uint16_t(command^(1u<<(fault-2))),0};
        }
        return {true,command,0};
    }
    fb::View map(unsigned page) {
        assert(!drops && maps++==page);
        fb::View v{page ? pfb : id,base+(page ? 0x100000u : 0u),4096};
        if (bad && (bad-1)/5==page) {
            switch ((bad-1)%5) {
            case 0: v.words=nullptr; break;
            case 1: v.words++; break;
            case 2: v.physical+=4096; break;
            case 3: v.length--; break;
            case 4: v.length++; break;
            }
        }
        if (page && bad==11) v.words=id;
        return v;
    }
    fb::View identity() { return map(0); }
    fb::View size() { return map(1); }
    bool release() { assert(++drops==1 && maps); return dropOk; }
};

static fb::Reading sampleMemory(uint32_t word,bool faults) {
    fb::Lease lease{now.generation,0,SimAperture::base,2};
    auto measure=[&](SimAperture &device,fb::Lease target,bool accept) {
        fb::Probe probe;
        fb::Reading r{{1,2,3,4},{5,6,7,8}};
        device.pfb[SimAperture::wordIndex]=word;
        assert(probe.take(device,target,r)==accept);
        assert(device.drops==(device.maps!=0));
        const auto count=device.calls;
        assert(!probe.take(device,lease,r) && device.calls==count);
        if (!accept) {
            assert(r.first.generation==1 && r.first.ordinal==2 && r.first.boot0==3 && r.first.sizeWord==4);
            assert(r.second.generation==5 && r.second.ordinal==6 && r.second.boot0==7 && r.second.sizeWord==8);
        } else {
            assert(device.calls==9 && device.maps==2);
            assert(r.first.ordinal==target.previous+1 && r.second.ordinal==target.previous+2);
            assert(r.first.sizeWord==word && r.second.sizeWord==word);
        }
        return r;
    };
    SimAperture valid;
    auto pair=measure(valid,lease,true);
    if (!faults) return pair;
    for (unsigned command=0;command<65536;++command) {
        SimAperture d;
        auto l=lease;
        l.command=d.command=uint16_t(command);
        l.previous=~uint64_t(0)-2;
        measure(d,l,command==2 || command==0x402);
    }
    for (unsigned i=0;i<6;++i) {
        SimAperture d;
        auto l=lease;
        switch (i) {
        case 0: l.generation=0; break;
        case 1: ++l.generation; break;
        case 2: l.previous=~uint64_t(0)-1; break;
        case 3: l.base=0; break;
        case 4: l.base++; break;
        case 5: l.base-=1u<<24; break;
        }
        measure(d,l,false);
        assert(!d.maps);
    }
    for (unsigned i=0;i<=11;++i) {
        SimAperture d;
        d.bad=i;
        d.dropOk=i!=0;
        measure(d,lease,false);
        assert(d.maps==(i>0 && i<=5 ? 1u : 2u));
    }
    for (unsigned at=1;at<=9;++at) for (unsigned kind=0;kind<18;++kind) {
        SimAperture d;
        d.failAt=at;
        d.fault=kind;
        measure(d,lease,false);
        assert(d.calls==at);
    }
    for (unsigned at=2;at<=7;++at) for (unsigned bit=0;bit<32;++bit) {
        SimAperture d;
        d.change=at;
        d.bit=bit;
        measure(d,lease,false);
        if (at==2) assert(d.maps==1);
    }
    std::puts("GP106 probe: 65536 PCI states, 162 transitions, 192 word changes; synthetic BAR only.");
    return pair;
}
}
