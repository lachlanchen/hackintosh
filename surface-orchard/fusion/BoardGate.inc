// SPDX-License-Identifier: GPL-2.0-only
// Replaces the inventory-only predicate in the two companion builds.
// These are terminal, one-shot reports. An unanswered board request
// leaves the camera and station closed, even after a clean inventory.
inline bool boardResult(IOService &g) {
    auto value=[&](const char *key) -> uint64_t {
        OSObject *raw=g.copyProperty(key);
        auto n=OSDynamicCast(OSNumber,raw);
        const uint64_t result=n!=nullptr ? n->unsigned64BitValue() : UINT64_MAX;
        OSSafeReleaseNULL(raw);
        return result;
    };
    const bool layout=same(g,"OrchardBoardState","layout-checked-and-released");
    const bool absent=!g.getProperty("OrchardBoardVersion") &&
        !g.getProperty("OrchardBoardImages") && !g.getProperty("OrchardBoardPreOS");
    if (!layout && !absent) return false;
#ifdef ORCHARD_DOMAIN_LEASE
    if (!same(g,"OrchardPathPolicy","domains-v2")) return false;
    if (same(g,"OrchardCapacityState","init-needed-and-released")) {
        if (g.getProperty("OrchardEnginePaths")) return false;
    } else {
        const auto engines=value("OrchardEnginePaths");
        const auto present=same(g,"OrchardCapacityState","unknown-table-and-released") ?
                           0 : value("OrchardCopyMask");
        if (engines>UINT32_MAX || present>=16 ||
            !orchard_paths_valid(static_cast<uint32_t>(engines),static_cast<unsigned>(present)))
            return false;
    }
#endif
    if (same(g,"OrchardCapacityState","size-confirmed-and-released")) {
        const auto mask=value("OrchardCopyMask"),alone=value("OrchardUnsharedMask");
        return absent && same(g,"OrchardBoardState","not-applicable") &&
            number(g,"OrchardVRAMMiB",6144) && (number(g,"OrchardAddressableMiB",6144) ||
            number(g,"OrchardAddressableMiB",5760)) && mask && mask<16 && !(alone&~mask);
    }
    if (g.getProperty("OrchardCopyMask") || g.getProperty("OrchardUnsharedMask") ||
        g.getProperty("OrchardVRAMMiB") || g.getProperty("OrchardAddressableMiB")) return false;
    if (same(g,"OrchardCapacityState","unknown-table-and-released"))
        return absent && same(g,"OrchardBoardState","not-applicable");
    if (!same(g,"OrchardCapacityState","init-needed-and-released")) return false;
    if (layout) {
        const auto version=value("OrchardBoardVersion"),count=value("OrchardBoardImages");
        const auto preos=g.getProperty("OrchardBoardPreOS");
        return version && version<UINT32_MAX && count && count<=8 &&
            (preos==kOSBooleanTrue || preos==kOSBooleanFalse);
    }
    return same(g,"OrchardBoardState","shadowed-and-released") ||
        same(g,"OrchardBoardState","no-header-and-released") ||
        same(g,"OrchardBoardState","unrecognized-and-released");
}

inline bool gpuReleased() {
    return released("OrchardGP106Qualification","orchard,gp106-board-trial",[](IOService &g) {
        return same(g,"OrchardAperturePolicy","board-v1") &&
#ifdef ORCHARD_DOMAIN_LEASE
            same(g,"OrchardDomainPolicy","direct-retain-v1") &&
            same(g,"OrchardPowerWindow","drain-v1") &&
            (same(g,"OrchardMapperCheck","private") || same(g,"OrchardMapperCheck","registered")) &&
#endif
            same(g,"OrchardApertureState","GP106-identified") &&
            same(g,"OrchardBAR0Check","physical-confirmed") &&
            number(g,"OrchardBoot0",0x136000a1) && number(g,"OrchardPCIDState",0) &&
            (number(g,"OrchardPCICommand",0) || number(g,"OrchardPCICommand",0x400)) &&
            g.getProperty("OrchardDecodeEnableIssued")==kOSBooleanTrue &&
            g.getProperty("OrchardDecodeRestored")==kOSBooleanTrue &&
            same(g,"OrchardTrainingMemoryState","training-memory-prepared-and-released") &&
            number(g,"OrchardTrainingMemoryStatus",0) && boardResult(g);
    });
}
