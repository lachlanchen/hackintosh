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
#ifdef ORCHARD_COLD_SURFACE
    // A capture is never extended from its own prefix. The cold reader must
    // compare all physical bytes, even for a 512 KiB independent reference.
    const bool complete=std::fread(aperture,1,sizeof(aperture),stdin)==sizeof(aperture) &&
                        std::fgetc(stdin)==EOF && !std::ferror(stdin);
#ifdef ORCHARD_GP106_NESTED
    const bool agrees=complete && nestedFixtureAgrees({aperture,sizeof(aperture)},ref);
#else
    const bool agrees=complete && surfaceFixtureAgrees({aperture,sizeof(aperture)},ref);
#endif
    std::fill_n(static_cast<volatile uint8_t *>(aperture),sizeof(aperture),uint8_t(0));
    return agrees ? 0 : 77;
#else
    const bool complete=std::fread(aperture,1,ref.span,stdin)==ref.span &&
                        std::fgetc(stdin)==EOF && !std::ferror(stdin);
    if (ref.span<sizeof(aperture))
        std::memcpy(aperture+ref.span,aperture,sizeof(aperture)-ref.span);
    const orchard::firmware::Bytes bytes{aperture,sizeof(aperture)};
    SurfaceMinimum report{};
    static_assert(sizeof(report)==4*sizeof(uint32_t));
    Layout l{};
    const auto verdict=complete ? reviewBank(bytes,ref,l) : Result::malformed;
#ifdef ORCHARD_SURFACE_REPORT
    constexpr size_t size=sizeof(report);
    // Only report this specific disagreement. Do not use this mode as
    // a fallback for the normal checker or accept its positive verdict.
    if (verdict==Result::ambiguous) compareSurfaceBank(bytes,ref,report);
#else
    constexpr size_t size=offsetof(SurfaceMinimum,conflicts);
    if (verdict==Result::layoutOnly) {
        const bool preos=l.preos.boot.bytes!=0;
        const auto blocks=devinit::placement::minimum(l,preos);
        report={blocks.imem,blocks.dmem,uint32_t(preos),0};
    }
#endif
    std::fill_n(static_cast<volatile uint8_t *>(aperture),sizeof(aperture),uint8_t(0));
    if (!report.imem || !report.dmem) return 77;
    return std::fwrite(&report,1,size,stdout)==size ? 0 : 1;
#endif
}
