// SPDX-License-Identifier: MIT
#include "GrDistribution.hpp"

namespace orchard::pascal::gr {
namespace {
constexpr uint32_t gpcBase(unsigned g) { return 0x500000u + g*0x8000u; }

bool decode(const Sample &a, const Sample &b, Topology &out) {
    if (!a.generation || a.generation!=b.generation || !a.ordinal || !b.ordinal ||
        b.ordinal!=a.ordinal+1 || a.boot0!=0x136000a1 || b.boot0!=a.boot0 ||
        !a.count || a.count!=b.count || a.count>sampleFields) return false;
    for (unsigned i=0; i<sampleFields; ++i) {
        if (a.fields[i].key!=b.fields[i].key || a.fields[i].value!=b.fields[i].value) return false;
        if (i>=a.count && (a.fields[i].key || a.fields[i].value)) return false;
    }
    out={};
    out.gpcs=a.fields[0].value & 31;
    if (a.fields[0].key!=0x409604 || !out.gpcs || out.gpcs>maxGPC ||
        a.count!=1+out.gpcs*(1+ppcs)) return false;
    unsigned n=1;
    for (unsigned g=0; g<out.gpcs; ++g) {
        const auto base=gpcBase(g);
        if (a.fields[n].key!=base+0x2608) return false;
        out.count[g]=a.fields[n++].value;
        for (unsigned p=0; p<ppcs; ++p) {
            if (a.fields[n].key!=base+0xc30+4*p) return false;
            out.mask[g][p]=a.fields[n++].value;
        }
    }
    Requirements size{};
    return requirements(out,size); // Includes disjointness and exact unit counts.
}

unsigned weight(unsigned x) {
    unsigned n=0;
    for (; x; x&=x-1) ++n;
    return n;
}

unsigned rowOffset(unsigned n) {
    switch (n) {
        case 1: case 2: case 5: case 7: return 1;
        case 3: case 13: return 2;
        case 10: case 15: return 6;
        case 11: return 7;
        case 14: return 5;
        default: return n%3 ? 3 : n%5 ? 5 : 7;
    }
}

// Work in doubled units, avoiding the parity-dependent scale in NVKM.
// Negative accumulators are not interpreted as very large unsigned values.
// Reject a layout rather than silently redistribute a fused-off unit.
bool tiles(const Topology &t, unsigned total, unsigned peak, unsigned &row, uint8_t (&tile)[32]) {
    static_assert(maxGPC < 0xff && maxUnits <= 32);
    const auto groups=t.gpcs;
    for (auto &v:tile) v=0xff;
    unsigned emitted=0, used[maxGPC]{};
    auto append=[&](unsigned g) {
        if (g>=groups || emitted>=total || ++used[g]>t.count[g]) return false;
        tile[emitted++]=static_cast<uint8_t>(g);
        return true;
    };
    if (!(groups&1) && total==4*groups) {
        // The GP104-family selector uses four rounds with fixed rotations.
        row=groups==2 ? 1 : groups==4 ? 4 : 5;
        for (unsigned r=0; r<4; ++r) {
            unsigned start=(r&1)*(groups/2);
            if (groups==4 && r>=2) start+=3;
            for (unsigned i=0; i<groups; ++i)
                if (!append((i+start)%groups)) return false;
        }
    } else {
        row=rowOffset(total);
        unsigned order[maxGPC]{};
        for (unsigned g=0; g<groups; ++g) {
            unsigned k=g;
            while (k && t.count[order[k-1]]<t.count[g]) {
                order[k]=order[k-1];
                --k;
            }
            order[k]=g;
        }
        int error[maxGPC]{};
        const int span=int(groups*peak);
        for (unsigned j=0; j<groups; ++j) error[j]=int(2*j*peak)-span;
        for (unsigned r=0; r<peak; ++r) {
            for (unsigned j=0; j<groups; ++j) {
                error[j]+=int(2*groups*t.count[order[j]]);
                if (error[j]<0) return false;
                if (error[j]>=span) {
                    if (!append(order[j])) return false;
                    error[j]-=2*span;
                }
            }
        }
    }
    return emitted==total;
}

bool generate(Distribution &out) {
    const Topology &t=out.topology;
    unsigned total=0, peak=0, minPartition=maxTPC;
    uint32_t counts=0, enabled=0;
    for (unsigned g=0; g<t.gpcs; ++g) {
        total+=t.count[g];
        if (t.count[g]>peak) peak=t.count[g];
        counts|=t.count[g]<<(4*g);
        enabled|=((1u<<t.count[g])-1)<<(g*maxTPC);
        for (auto mask:t.mask[g]) {
            unsigned n=weight(mask);
            if (n && n<minPartition) minPartition=n;
        }
    }
    unsigned row=0;
    uint8_t tile[32];
    if (!tiles(t,total,peak,row,tile)) return false;
    auto record=[&](uint32_t key, uint32_t value) {
        if (out.count<distributionFields) out.fields[out.count]={key,value};
        ++out.count;
    };

    // IDs use logical TPC indices; PPC masks below retain the physical gaps.
    uint32_t dist[(maxUnits+3)/4]{}, inverse[16]{};
    unsigned sm=0;
    for (unsigned local=0; local<peak; ++local) {
        for (unsigned g=0; g<t.gpcs; ++g) {
            if (local>=t.count[g]) continue;
            const auto base=gpcBase(g), unit=base+0x4000+local*0x800;
            record(unit+0x698,sm);
            record(base+0xc10+4*local,sm);
            record(unit+0x88,sm);
            dist[sm/4]|=((g<<4)|local)<<(8*(sm%4));
            inverse[g+maxGPC*(local/4)]|=sm<<(8*(local%4));
            ++sm;
        }
    }
    for (unsigned offset=0; offset<16; offset+=4) record(0x405870+offset,offset ? 0 : counts);
    for (unsigned offset=0; offset<16; offset+=4) record(0x406028+offset,offset ? 0 : counts);

    uint32_t packed[6]{};
    for (unsigned i=0; i<32; ++i) packed[i/6]|=uint32_t(tile[i]&7)<<(5*(i%6));
    const unsigned head=(total<<8)|row;
    unsigned normalized=total, shift=0, moduli=0;
    while (normalized<16) { normalized*=2; ++shift; }
    for (unsigned i=0; i<6; ++i) moduli|=((64u<<i)%normalized)<<(5*i);
    auto map=[&](uint32_t start) {
        for (unsigned i=0; i<6; ++i) record(start+4*i,packed[i]);
    };
    record(0x418bb8,head);
    map(0x418b08);
    record(0x41bfd0,head|(normalized<<16)|(shift<<21)|((32u%normalized)<<24));
    record(0x41bfe4,moduli);
    map(0x41bf00);
    record(0x4078bc,head);
    map(0x40780c);

    uint32_t skip[8]{};
    for (unsigned g=0; g<t.gpcs; ++g) {
        for (unsigned mask:t.mask[g]) {
            unsigned excess=weight(mask);
            while (excess>minPartition) {
                const unsigned bit=mask&(~mask+1u);
                skip[g/4]|=bit<<(8*(g%4));
                mask^=bit;
                --excess;
            }
        }
    }
    for (unsigned i=0; i<8; ++i) record(0x4064d0+4*i,skip[i]);
    record(0x406500,0);
    record(0x405b00,(total<<8)|t.gpcs);
    record(0x4041c4,enabled);
    for (unsigned i=0; i<(sm+3)/4; ++i) record(0x405b60+4*i,dist[i]);
    for (unsigned i=0; i<16; ++i) record(0x405ba0+4*i,inverse[i]);
    return sm==total && out.count<=distributionFields;
}

bool prepare(const Sample &first, const Sample &second, Distribution &next) {
    if (!decode(first,second,next.topology) || !generate(next)) return false;
    next.generation=second.generation;
    next.ordinal=second.ordinal;
    return true;
}
}

bool distribution(const Sample &first, const Sample &second, Distribution &out) {
    Distribution next{};
    if (!prepare(first,second,next)) return false;
    out=next;
    return true;
}

bool consistent(const Sample &first, const Sample &second, const Distribution &image) {
    Distribution expected{};
    if (!prepare(first,second,expected) || image.count!=expected.count ||
        image.generation!=expected.generation || image.ordinal!=expected.ordinal ||
        image.topology.gpcs!=expected.topology.gpcs) return false;
    for (unsigned g=0; g<maxGPC; ++g) {
        if (image.topology.count[g]!=expected.topology.count[g]) return false;
        for (unsigned p=0; p<ppcs; ++p)
            if (image.topology.mask[g][p]!=expected.topology.mask[g][p]) return false;
    }
    for (unsigned i=0; i<distributionFields; ++i)
        if (image.fields[i].key!=expected.fields[i].key ||
            image.fields[i].value!=expected.fields[i].value) return false;
    return true;
}
}
