// SPDX-License-Identifier: MIT
// The upstream HS encoder and the hash-qualified component stream are
// available only in the optional host comparison. No controller may run.
#include "../gpu/gp106/AcrSpace.hpp"
#include <cstdlib>

namespace {
namespace frame=orchard::pascal::frame;
namespace map=frame::acr;
constexpr uint64_t pageBytes=orchard::pascal::page;

class NoPort final : public sec2boot::QueuePort {
    bool owned(const sec2boot::Lease &,sec2boot::Stamp &) override { std::abort(); }
    bool read(sec2boot::Permit,sec2boot::Input,uint32_t &) override { std::abort(); }
    bool write(sec2boot::Permit,sec2boot::Output,uint32_t) override { std::abort(); }
};

uint64_t little(const uint8_t *p) {
    uint64_t v;
    std::memcpy(&v,p,sizeof(v));
    return v;
}

static void verifyMapped(const Components &c,const Plan &p,const std::vector<uint8_t> &relative) {
    NoPort port;
    constexpr uint64_t high=uint64_t(1)<<32, last=(uint64_t(1)<<47)-pageBytes;
    constexpr frame::Sample a{1,1,0x136000a1,0x307},b{1,2,0x136000a1,0x307};
    constexpr map::Backing pins{1,2,3,{high,last,pageBytes,high-pageBytes,3*pageBytes},2*pageBytes};
    for (uint64_t base : {uint64_t(p.perCopy),high-p.perCopy,high,high+pageBytes}) {
        map::Space space(port);
        map::Layout layout{};
        map::Mirror tables{};
        frame::Grant g{1,5,{base,64*1024*1024},64,1,1,0};
        assert(space.prepare(a,b,g,pins,layout,tables));
        const auto m=layout.images;
        const auto region=layout.banks;
        std::vector<uint8_t> shadow(p.perCopy);
        assert(stagePlacedBank(c,region,shadow.data(),shadow.size()));
        std::vector<uint8_t> check(relative);
        for (const auto &slot : p.slots) for (unsigned off : {36u,64u}) {
            auto *field=check.data()+slot.loaderData+off;
            const uint64_t address=little(field)+region.shadowStart+p.perCopy;
            std::memcpy(field,&address,sizeof(address));
        }
        assert(shadow==check);
        Bootstrap actual{},expected{};
        assert(stageBootstrap(c,region,m,actual));
        orchard_hs_reference(c.loadBoot.p,c.load.p,0,m.loadVA,region.shadowStart,
            expected.loadPages,expected.sec2Boot,expected.sec2Dmem,&expected.sec2Start);
        orchard_hs_reference(c.unloadBoot.p,c.unload.p,1,m.unloadVA,region.shadowStart,
            expected.unloadPages,expected.pmuBoot,expected.pmuDmem,&expected.pmuStart);
        assert(!std::memcmp(&actual,&expected,sizeof(actual)));

        // Look up the image using the reference descriptor, walking from
        // the instance. Never turn a device address into a CPU pointer.
        const auto root=little(tables.instance+0x200)&~(pageBytes-1);
        assert(root==layout.tables.offset);
        for (unsigned i=0;i<6;++i) {
            const uint8_t *descriptor=i==5 ? expected.pmuDmem : expected.sec2Dmem;
            const auto va=little(descriptor+36)+(i==5 ? 0 : i*pageBytes);
            const uint64_t index[]={va>>47 & 3,va>>38 & 511,va>>29 & 511,
                                    2*(va>>21 & 255)+1,va>>12 & 511};
            uint64_t offset=0;
            for (unsigned j=0;j<4;++j) {
                const auto entry=little(tables.tables+offset+8*index[j]);
                const auto target=(entry>>8)<<12;
                assert((entry&255)==2 && target>=root && target-root<sizeof(tables.tables));
                offset=target-root;
            }
            const auto entry=little(tables.tables+offset+8*index[4]);
            const auto io=(entry>>8)<<12;
            assert((entry&255)==0x6d);
            const uint8_t *mapped=io==pins.unload ? actual.unloadPages : nullptr;
            for (unsigned n=0;n<5;++n) if (io==pins.load[n]) mapped=actual.loadPages+n*pageBytes;
            auto *wanted=i==5 ? expected.unloadPages : expected.loadPages+i*pageBytes;
            assert(mapped && !std::memcmp(mapped,wanted,pageBytes));
        }
        map::Mirror first=tables,second=tables;
        assert(space.confirm(pins,first,pins,second));
    }
    std::puts("ACR: four placed banks, 24 translated pages and two HS descriptors per setup. No I/O.");
}
}
