// SPDX-License-Identifier: MIT
// Host-only parser. Do not link DEVINIT or any hardware adapter.
#include "../gpu/gp106/BankReference.hpp"
#include "../gpu/gp106/DevinitLayout.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

using namespace orchard::vbios;
static_assert(__BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__);
static_assert(sizeof(BankReference)==40 && offsetof(BankReference,digest)==8);

int main() {
    static uint8_t aperture[0x90000];
    BankReference ref{};
    if (std::fread(&ref,1,sizeof(ref),stdin)!=sizeof(ref) ||
        (ref.span!=0x80000 && ref.span!=sizeof(aperture))) return 77;
    const bool complete=std::fread(aperture,1,ref.span,stdin)==ref.span &&
                        std::fgetc(stdin)==EOF && !std::ferror(stdin);
    if (ref.span<sizeof(aperture))
        std::memcpy(aperture+ref.span,aperture,sizeof(aperture)-ref.span);
    Layout l{};
    const auto verdict=complete ? reviewBank({aperture,sizeof(aperture)},ref,l) : Result::malformed;
    std::fill_n(static_cast<volatile uint8_t *>(aperture),sizeof(aperture),uint8_t(0));
    if (verdict!=Result::layoutOnly) return 77;
    const bool preos=l.preos.boot.bytes!=0;
    const auto blocks=devinit::placement::minimum(l,preos);
    if (!blocks.imem || !blocks.dmem) return 77;
    uint32_t report[]={blocks.imem,blocks.dmem,uint32_t(preos)};
    return std::fwrite(report,1,sizeof(report),stdout)==sizeof(report) ? 0 : 1;
}
