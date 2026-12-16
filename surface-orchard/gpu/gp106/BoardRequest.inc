// SPDX-License-Identifier: MIT
IOReturn OrchardGP106Qualification::boardOnce(IOPCIDevice *pci) {
    using namespace orchard::pascal::frame;
    Receipt receipt{};
    if (!board.take(receipt)) return kIOReturnNotReady;
    if (!setProperty("OrchardBoardState","checking")) return kIOReturnNoMemory;
    CapacitySession session{{pci,this,this},binding,powerGeneration};
    // Allocate before opening the endpoint. The window scrubs any image
    // before returning. Neither the image nor its offsets leave the kernel.
    session.scratch=static_cast<BoardScratch *>(IOMalloc(sizeof(BoardScratch)));
    if (!session.scratch) {
        setProperty("OrchardBoardState","allocation-failed");
        return kIOReturnNoMemory;
    }
    BoardEvidence report{};
    const char *error=readCapacity(session,receipt,report);
    IOFree(session.scratch,sizeof(BoardScratch));
    session.scratch=nullptr;
    if (error || !session.released(receipt)) {
        setProperty("OrchardBoardState","read-not-confirmed");
        return kIOReturnIOError;
    }
    const char *state;
    switch (report.state) {
    case BoardStatus::Shadowed: state="shadowed-and-released"; break;
    case BoardStatus::NoHeader: state="no-header-and-released"; break;
    case BoardStatus::Unrecognized: state="unrecognized-and-released"; break;
    case BoardStatus::Layout: {
#ifdef ORCHARD_ENGINE_PATHS
        constexpr unsigned versionBits=ORCHARD_WORD_PROPERTY_BITS;
#else
        constexpr unsigned versionBits=32;
#endif
#ifdef ORCHARD_BOOT_LIMITS
        if (!setProperty("OrchardInitBlocks",report.initBlocks,32) ||
            (report.preos && !setProperty("OrchardCombinedBlocks",report.combinedBlocks,32)))
            return kIOReturnNoMemory;
#ifdef ORCHARD_PMU_WINDOW
        if (!setProperty("OrchardPmuResult",orchard::pascal::pmu::encode(report.power),32))
            return kIOReturnNoMemory;
#endif
#endif
        if (!setProperty("OrchardBoardVersion",report.version,versionBits) ||
            !setProperty("OrchardBoardImages",report.images,32) ||
            !setProperty("OrchardBoardPreOS",report.preos ? kOSBooleanTrue : kOSBooleanFalse))
            return kIOReturnNoMemory;
        state="layout-checked-and-released";
        break;
    }
    default: return kIOReturnIOError;
    }
    return setProperty("OrchardBoardState",state) ? kIOReturnSuccess : kIOReturnNoMemory;
}
