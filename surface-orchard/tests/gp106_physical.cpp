// SPDX-License-Identifier: MIT
#include "../gpu/gp106/PhysicalBar.hpp"
#include "../gpu/gp106/Aperture.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

namespace {
constexpr unsigned start=0xb0000000u;
struct Range {
    uint64_t source, address;
    unsigned size, contiguous;
    unsigned getLength() const { return size; }
    uint64_t getVirtualAddress() const { return address; }
};

struct Bus {
    Range bar{start,0,1<<24,1<<24}, page{start,0x100000000ull,4096,4096};
    bool present=true, map=true, protection=true, stable=true, same=true, owner=true;
    unsigned raw=start, descriptors=0, registers=0, maps=0, reads=0, writes=0;
    const char *detail=nullptr;
    Range *descriptor() { return present && (++descriptors==1 || stable) ? &bar : nullptr; }
    unsigned registerValue() { return ++registers==1 || same ? raw : raw+(1<<24); }
    bool matches(Range *r,unsigned value,unsigned size) {
        return r->source==value && r->contiguous==size;
    }
    Range *firstPage(Range *r) {
        assert(r==&bar && !writes && !reads && maps==0);
        ++maps;
        return map ? &page : nullptr;
    }
    bool readOnly(Range *r) { return r==&page && protection; }
    bool owned() const { return owner; }
    bool mapBAR0Page() { return !(detail=orchard::barPage(*this)); }
    bool openExclusive() { return true; }
    orchard::Config sample() { return {true,uint16_t(writes==1 ? 2 : 0),0}; }
    bool memoryEnable(bool enable) {
        assert(maps==1 && !detail && writes==(enable ? 0u : 1u));
        ++writes;
        return !enable;
    }
    unsigned readBoot0() { assert(!detail && writes==1); ++reads; return 0x136000a1; }
};

void check(Bus b,const char *reason,bool mapped) {
    orchard::Evidence evidence{};
    auto result=orchard::identify(b,evidence,true);
    assert(b.maps==unsigned(mapped));
    if (!reason) {
        assert(!strcmp(result,"GP106-identified") && !b.detail && b.reads==1 && b.writes==2);
        assert(evidence.changed && evidence.restored && evidence.read && b.registers==2);
        return;
    }
    assert(!strcmp(result,"BAR0-not-confirmed") && b.detail && !strcmp(b.detail,reason));
    assert(!b.reads && !b.writes && !evidence.read && !evidence.changed && !evidence.restored);
}
}

int main() {
    check({},nullptr,true);
    for (unsigned i=0;i<32;++i) {
        Bus b;
        b.raw^=1u<<i;
        check(b,i<24 ? "register" : "descriptor-physical",false);
    }
    for (unsigned i=0;i<64;++i) {
        Bus a,b;
        a.bar.source^=1ull<<i;
        b.page.source^=1ull<<i;
        check(a,"descriptor-physical",false);
        check(b,"map-physical",true);
    }
    Bus b;
    b.raw=0; check(b,"register",false);
    b={}; b.present=false; check(b,"no-descriptor",false);
    b={}; b.bar.size--; check(b,"descriptor-length",false);
    b={}; b.bar.contiguous--; check(b,"descriptor-physical",false);
    b={}; b.map=false; check(b,"map-failed",true);
    b={}; b.protection=false; check(b,"map-protection",true);
    b={}; b.page.address=0; check(b,"map-range",true);
    b={}; b.page.address++; check(b,"map-range",true);
    b={}; b.page.size++; check(b,"map-range",true);
    b={}; b.page.contiguous--; check(b,"map-physical",true);
    b={}; b.owner=false; check(b,"owner-changed",true);
    b={}; b.same=false; check(b,"owner-changed",true);
    b={}; b.stable=false; check(b,"owner-changed",true);
    puts("GP106 physical BAR0: one simulated read; 173 rejected cases before decode.");
}
