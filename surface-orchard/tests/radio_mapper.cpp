// SPDX-License-Identifier: MIT
#include "../radio/mapper/RadioTrial.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace orchard::radio;
namespace {
constexpr Binding stable{13,27,9,0x4000,0x8000,0};
constexpr Segment high{(1ull<<32)-stagingBytes,stagingBytes,stagingBytes,1};

struct Host {
    Binding replacement=stable;
    unsigned changeAt=0, rangeAt=0, syncAt=0, corruptAt=0;
    unsigned bindings=0, ranges=0, syncs=0, releases=0;
    bool allocated=false,prepared=false,failAlloc=false,failPrepare=false,failRelease=false;
    uint8_t data[stagingBytes+2]{};
    Binding binding() {
        return ++bindings==changeAt ? replacement : stable;
    }
    uint8_t *allocate() {
        assert(!allocated && !prepared && !releases);
        if (failAlloc) return nullptr;
        allocated=true;
        std::memset(data,0xaa,sizeof(data));
        return data+1;
    }
    bool prepare() {
        assert(allocated && !prepared && !releases);
        for (unsigned i=1;i<=stagingBytes;++i) assert(!data[i]);
        prepared=!failPrepare;
        return prepared;
    }
    Segment range() {
        assert(allocated && prepared && !releases);
        Segment s=high;
        if (++ranges==rangeAt) s.address-=blockBytes;
        return s;
    }
    bool outbound() {
        assert(allocated && prepared && ranges==syncs+1 && !releases && syncs<10);
        const unsigned n=10-syncs;
        for (unsigned i=0;i<stagingBytes;++i)
            assert(data[i+1]==(i<n*blockBytes ? uint8_t(i*17u^n) : 0));
        ++syncs;
        if (corruptAt==syncs) data[stagingBytes]^=1;
        return syncAt!=syncs;
    }
    bool release() {
        assert(!releases++);
        if (allocated) assert(data[0]==0xaa && data[stagingBytes+1]==0xaa);
        prepared=allocated=false;
        return !failRelease;
    }
};
void check(Host host,Result result) {
    assert(exercise(host)==result && !host.prepared && !host.allocated);
    assert(host.releases==(result==Result::refused ? 0u : 1u));
}
}

int main() {
    assert(stable.valid() && high.valid(stagingBytes));
    for (unsigned n=0;n<65536;++n) {
        Binding b=stable;
        b.command=uint16_t(n);
        assert(b.valid()==(n==0 || n==2 || n==1024 || n==1026));
    }
    for (int delta=-4096;delta<=4096;++delta) {
        Segment s=high;
        s.address+=delta;
        assert(s.valid(stagingBytes)==(delta<=0 && delta%int(blockBytes)==0));
    }
    for (unsigned i=0;i<9;++i) {
        Segment s=high;
        switch (i) {
        case 0: s.address=0; break;
        case 1: s.address=~uint64_t(0)-255; break;
        case 2: --s.bytes; break;
        case 3: ++s.bytes; break;
        case 4: ++s.next; break;
        case 5: --s.next; break;
        case 6: ++s.count; break;
        case 7: s.count=0; break;
        case 8: s.bytes=s.next=0; break;
        }
        assert(!s.valid(stagingBytes) && !s.valid(0));
    }
    Host ok;
    assert(exercise(ok)==Result::passed && ok.syncs==10 && ok.ranges==11 && ok.releases==1);
    unsigned rejected=0;
    for (unsigned index=1;index<=ok.bindings;++index) for (unsigned change=0;change<10;++change) {
        Host host;
        host.changeAt=index;
        auto &b=host.replacement;
        switch (change) {
        case 0: b.endpoint=0; break;
        case 1: b.mapper=b.endpoint; break;
        case 2: b.generation=0; break;
        case 3: b.system=1; break;
        case 4: b.selected=b.system; break;
        case 5: b.command=4; break;
        case 6: ++b.generation; break;
        case 7: b.selected+=8; break;
        case 8: ++b.mapper; break;
        case 9: b.command=2; break;
        }
        check(host,index==1 && !b.valid() ? Result::refused : Result::changed);
        ++rejected;
    }
    for (unsigned i=1;i<=ok.ranges;++i) {
        Host host;
        host.rangeAt=i;
        check(host,Result::changed);
    }
    for (unsigned i=1;i<=ok.syncs;++i) {
        Host host;
        host.corruptAt=i;
        check(host,Result::changed);
        host.syncAt=i;
        check(host,Result::synchronization);
        host.failRelease=true;
        check(host,Result::release);
    }
    Host cold;
    cold.failAlloc=true;
    check(cold,Result::allocation);
    cold.failAlloc=false;
    cold.failPrepare=true;
    check(cold,Result::preparation);
    cold.failPrepare=false;
    cold.failRelease=true;
    check(cold,Result::release);
    std::printf("Marvell: 65536 PCI commands, 8193 address edges, %u binding changes, 10 lengths. Host only.\n",
                rejected);
}
