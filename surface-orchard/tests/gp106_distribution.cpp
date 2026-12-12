// SPDX-License-Identifier: MIT
#include "../gpu/gp106/GrDistribution.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace orchard::pascal::gr;
#ifdef ORCHARD_DISTRIBUTION_ORACLE
extern "C" unsigned reference_routing(unsigned, const uint32_t *, const uint32_t *, unsigned,
                                      uint32_t *, uint32_t *);
#endif

namespace {
unsigned accepted, refused, faults;

Sample sample(unsigned groups, unsigned code) {
    Sample s{9,1,0x136000a1,1,{}};
    s.fields[0]={0x409604,groups|0x00600000};
    for (unsigned g=0;g<groups;++g) {
        unsigned n=1+code%5;
        code/=5;
        unsigned base=0x500000+g*0x8000;
        s.fields[s.count++]={base+0x2608,n};
        uint32_t part[3]{};
        for (unsigned u=0;u<n;++u) part[(g+u)%3]|=1u<<((u+g)%5);
        for (unsigned p=0;p<3;++p) s.fields[s.count++]={base+0xc30+4*p,part[p]};
    }
    return s;
}

uint32_t field(const Distribution &out, unsigned key) {
    for (unsigned i=0;i<out.count;++i)
        if (out.fields[i].key==key) return out.fields[i].value;
    assert(false);
    return 0;
}

void compare(const Sample &a) {
    Sample b=a;
    ++b.ordinal;
    Distribution image{};
    const bool ok=distribution(a,b,image);
#ifdef ORCHARD_DISTRIBUTION_ORACLE
    uint32_t inKeys[sampleFields]{}, inValues[sampleFields]{};
    uint32_t keys[distributionFields]{}, values[distributionFields]{};
    for (unsigned i=0;i<a.count;++i) {
        inKeys[i]=a.fields[i].key;
        inValues[i]=a.fields[i].value;
    }
    unsigned n=reference_routing(a.count,inKeys,inValues,distributionFields,keys,values);
    assert(bool(n)==ok && n==image.count);
    for (unsigned i=0;i<n;++i)
        assert(keys[i]==image.fields[i].key && values[i]==image.fields[i].value);
#endif
    if (!ok) { ++refused; return; }
    ++accepted;
    assert(consistent(a,b,image));
    const auto &t=image.topology;
    const auto total=field(image,0x405b00)>>8;
    assert(image.count==3*total+57+(total+3)/4);
    unsigned visited[maxGPC]{};
    for (unsigned sm=0;sm<total;++sm) {
        auto loc=(field(image,0x405b60+4*(sm/4))>>((sm%4)*8))&255u;
        auto g=loc>>4, u=loc&15u;
        assert(g<t.gpcs && u<t.count[g] && !(visited[g]&(1u<<u)));
        visited[g]|=1u<<u;
        auto inv=field(image,0x405ba0+4*(g+6*(u/4)));
        assert(((inv>>(8*(u%4)))&255u)==sm);
    }
    for (unsigned g=0;g<t.gpcs;++g) assert(visited[g]==(1u<<t.count[g])-1);
}

void bad(Sample a, Sample b) {
    Distribution out{};
    out.generation=0xdeadbeef;
    out.fields[0].value=0x12345678;
    const Distribution before=out;
    assert(!distribution(a,b,out) && !std::memcmp(&out,&before,sizeof(out)));
    ++faults;
}

void failures() {
    Sample a=sample(2,24), b=a;
    ++b.ordinal;
    bad(a,a);
    bad(b,a);
    Sample c=b;
    ++c.generation;
    bad(a,c);
    c=b;
    ++c.ordinal;
    bad(a,c);
    const auto both=[](Sample one) { Sample two=one; ++two.ordinal; bad(one,two); };
    c=a; c.ordinal=~uint64_t(0); both(c);
    c=a; c.ordinal=0; both(c);
    c=a; c.generation=0; both(c);
    c=a; ++c.boot0; both(c);
    for (unsigned n=0;n<=sampleFields+1;++n) {
        if (n==a.count) continue;
        c=a; c.count=n; both(c);
    }
    for (unsigned i=0;i<sampleFields;++i) {
        c=a; c.fields[i].key^=4; both(c);
        c=b; c.fields[i].value^=1; bad(a,c);
        c=b; c.fields[i].key^=4; bad(a,c);
    }
    c=a; c.fields[0].value=0; both(c);
    c=a; c.fields[0].value=7; both(c);
    c=a; c.fields[1].value=4; both(c);
    c=a; c.fields[2].value|=c.fields[3].value; both(c);
    c=a; c.fields[4].value|=32; both(c);

    Distribution canonical{};
    assert(distribution(a,b,canonical));
    static_assert(sizeof(Distribution)==16+sizeof(Topology)+4+8*distributionFields);
    // All fields are integer types and there is no padding in this image.
    for (unsigned i=0;i<sizeof(Distribution)*8;++i) {
        Distribution changed=canonical;
        reinterpret_cast<uint8_t *>(&changed)[i/8]^=1u<<(i%8);
        assert(!consistent(a,b,changed));
        ++faults;
    }
}
}

int main() {
    unsigned cases=1;
    for (unsigned g=1;g<=maxGPC;++g) {
        cases*=maxTPC;
        for (unsigned code=0;code<cases;++code) compare(sample(g,code));
    }
    std::printf("GR distribution: %u count layouts accepted, %u refused\n",accepted,refused);
    assert(accepted==2302 && refused==17228);
    for (unsigned mask=1;mask<1024;++mask) {
        Sample s=sample(1,0);
        for (unsigned i=1;i<s.count;++i) s.fields[i].value=0;
        for (unsigned u=0;u<5;++u) {
            unsigned owner=(mask>>(2*u))&3;
            if (owner) {
                ++s.fields[1].value;
                s.fields[1+owner].value|=1u<<u;
            }
        }
        compare(s);
    }
    assert(accepted==2302+1023);
    failures();
    std::printf("GR routing: 1023 partition layouts, %u stale or damaged images rejected.\n",faults);
}
