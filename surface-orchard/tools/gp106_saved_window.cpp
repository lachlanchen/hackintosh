// SPDX-License-Identifier: MIT
// Exactly one private, complete window on stdin. Never link a device or transfer worker.
#include "gp106_saved_window.hpp"
#include "gp106_cached.hpp"
#include <algorithm>
#ifndef ORCHARD_HOST_PREOS
#error "Include the PRE_OS final-word comparison"
#endif

static void compare(const orchard::vbios::CacheGeometry &geometry,const uint8_t *sample) {
    using namespace orchard::vbios::saved;
    auto little=[](const uint8_t *b) {
        return uint32_t(b[0])|(uint32_t(b[1])<<8)|(uint32_t(b[2])<<16)|(uint32_t(b[3])<<24);
    };
    const uint32_t word=little(sample),trace=little(sample+4);
    const auto result=compareCapacity(geometry,word,trace);
    if (result==Capacity::unknown) {
        std::puts("No comparable released sample and paired board estimates.");
        return;
    }
    const auto imem=word&511,dmem=(word>>9)&511;
    std::printf("Released sample: %u IMEM, %u DMEM blocks. %u sample pairs.\n",
                imem,dmem,orchard_power_samples(word,trace));
#ifdef ORCHARD_PMU_LINES
    if (trace&OrchardLinesChecked)
        std::printf("Local IRQ mask: %s. External error valid: %s. CPUCTL still nonzero.\n",
                    trace&OrchardLocalMask ? "nonzero" : "zero",
                    trace&OrchardExternalError ? "set" : "clear");
    else std::puts("No local IRQ mask or external error sample.");
#endif
    if (result==Capacity::fits)
        std::printf("Capacity only: fits both estimates with %u IMEM and %u DMEM blocks spare.\n",
                    imem-(geometry.combined>>16),dmem-(geometry.combined&65535u));
    else std::puts("Insufficient controller capacity for the estimated layout.");
    if (orchard_power_reason(word)!=OrchardQuiet)
        std::puts("Nonzero CPUCTL. This observation cannot establish exclusive ownership.");
    std::puts("No programming grant, firmware transfer or compute result. No new hardware request.");
}

// Host reference protocol. Return counts, never pointers, firmware, an
// executable layout or a positive device status.
static void counts(const orchard::vbios::CacheGeometry &g) {
    using namespace orchard::vbios;
    const auto &i=g.words;
    const auto &p=g.preosProgram;
    if (!g.nested || !g.opaquePreos || !g.banks || !g.biosData || !g.init || g.combined!=g.init ||
        !i.available || !i.firstDevinit || !i.directCount || !i.tags || !p.tags ||
        g.check!=CacheGeometry::Check::measured || g.conflicts!=(tableTail|scriptTail|tableSpan) ||
        i.stagedOnly.claimed || i.stagedOnly.overlapsToken) return;
    std::printf("[%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u]\n",
                i.tags,i.zeroWords*4,i.dataWords,(g.init&65535u)*256u,
                p.tags,p.zeroWords*4,p.dataWords,(p.dataWords*4+255u)&~255u,
                i.stagedOnly.bytes,i.stagedOnly.nonzero,i.script.nonzero,i.trailingZeros);
}

int main(int argc,char **argv) {
    const bool cached=argc==2 && !std::strcmp(argv[1],"--cached-power");
    const bool cross=argc==2 && !std::strcmp(argv[1],"--counts");
    if (argc!=1 && !cached && !cross) return 2;
    static uint8_t aperture[0x90000];
    uint8_t sample[8]{};
    const bool complete=std::fread(aperture,1,sizeof(aperture),stdin)==sizeof(aperture) &&
                        (!cached || std::fread(sample,1,sizeof(sample),stdin)==sizeof(sample)) &&
                        std::fgetc(stdin)==EOF && !std::ferror(stdin);
    orchard::vbios::CacheGeometry geometry{};
    const orchard::firmware::Bytes bytes{aperture,sizeof(aperture)};
    const int rc=complete && !cross ? orchard::vbios::saved::report(bytes,true,true,&geometry) : 77;
    if (complete && cross && orchard::vbios::saved::record(bytes,geometry,true)) counts(geometry);
    std::fill_n(static_cast<volatile uint8_t *>(aperture),sizeof(aperture),uint8_t(0));
    if (cached && complete) compare(geometry,sample);
    return cached ? 77 : rc;
}
