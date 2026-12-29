// SPDX-License-Identifier: MIT
// Host-only. Never enroll the input as its own reference.
#include "../gpu/gp106/BankReference.hpp"
#include <algorithm>
#include <cstdio>

#if !defined(ORCHARD_GP106_NESTED) || defined(KERNEL)
#error "Expected the separate GP106 nested host build"
#endif

int main() {
    using namespace orchard::vbios;
    static uint8_t aperture[0x90000];
    const bool full=std::fread(aperture,1,sizeof(aperture),stdin)==sizeof(aperture) &&
                    std::getc(stdin)==EOF && !std::ferror(stdin);
    const orchard::firmware::Bytes input{aperture,sizeof(aperture)};
    Layout layout{};
    NestedCounts stats{};
    const bool closed=inspect(input,layout)==Result::wrongDevice && !layout.images;
    if (full && closed && nestedSurvey(input,stats))
        std::printf("[%u,%u,%u,%u,%u,%u]\n",stats.codeBlocks,stats.initialWords,
                    stats.tableWords,stats.scriptWords,stats.skippedBytes,stats.finalPadding);
    std::fill_n(static_cast<volatile uint8_t *>(aperture),sizeof(aperture),uint8_t(0));
    return closed ? 77 : 1;
}
