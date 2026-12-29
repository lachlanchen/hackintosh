// SPDX-License-Identifier: MIT
#include "../tools/gp106_cached.hpp"
#include <cassert>

int main() {
    using namespace orchard::vbios;
    using namespace orchard::vbios::saved;
    CacheGeometry g{};
    g.banks=2;
    g.nested=g.biosData=true;
    g.check=CacheGeometry::Check::measured;
    g.init=(63u<<16)|89;
    g.combined=(64u<<16)|90;
    constexpr uint32_t base=ORCHARD_TRACE_TAG|(1165u<<8)|OrchardScrubBoth;
#ifdef ORCHARD_PMU_LINES
    constexpr uint32_t trace=base|OrchardLinesChecked;
#else
    constexpr uint32_t trace=base;
#endif
    constexpr uint32_t marker=0x60000000u|(OrchardHaltClear<<18);
    for (unsigned code=0;code<=511;++code) for (unsigned data=0;data<=511;++data) {
        const auto result=compareCapacity(g,marker|(data<<9)|code,trace);
        assert(result==(!code || !data ? Capacity::unknown :
                        (code<64 || data<90) ? Capacity::insufficient : Capacity::fits));
    }
    constexpr uint32_t status=marker|(256u<<9)|256;
    assert(compareCapacity(g,status,trace)==Capacity::fits);
#ifdef ORCHARD_PMU_LINES
    assert(compareCapacity(g,status,base)==Capacity::unknown);
    assert(compareCapacity(g,status,0x38000000u|(1165u<<8)|OrchardScrubBoth)==Capacity::unknown);
    constexpr unsigned otherStates[]={OrchardQuiet,OrchardHaltPending};
    for (unsigned flags=0;flags<4;++flags) {
        const auto candidate=trace|(flags<<26);
        assert(compareCapacity(g,status,candidate)==Capacity::fits);
        assert(compareCapacity(g,status,candidate^OrchardLinesChecked)==Capacity::unknown);
        for (unsigned kind:otherStates) {
            const auto other=0x60000000u|(kind<<18)|(256u<<9)|256;
            assert(compareCapacity(g,other,candidate)==Capacity::unknown);
            assert(compareCapacity(g,other,base)==Capacity::fits);
        }
    }
#endif
    for (unsigned i=0;i<9;++i) {
        auto changed=g;
        switch (i) {
        case 0: changed.banks=0; break;
        case 1: changed.biosData=false; break;
        case 2: changed.nested=false; break;
        case 3: changed.check=CacheGeometry::Check::pointers; break;
        case 4: changed.init=0; break;
        case 5: changed.combined=(62u<<16)|90; break;
        case 6: changed.combined=(64u<<16)|88; break;
        case 7: changed.combined=(512u<<16)|90; break;
        case 8: changed.combined=(64u<<16)|512; break;
        }
        assert(compareCapacity(changed,status,trace)==Capacity::unknown);
    }
    assert(compareCapacity(g,status,trace^ORCHARD_TRACE_TAG)==Capacity::unknown);
    assert(compareCapacity(g,status,ORCHARD_TRACE_TAG|OrchardScrubBoth)==Capacity::unknown);
    assert(compareCapacity(g,0x60000000u|(OrchardBusyCore<<18),trace)==Capacity::unknown);
    assert(compareCapacity(g,~0u,~0u)==Capacity::unknown);
}
