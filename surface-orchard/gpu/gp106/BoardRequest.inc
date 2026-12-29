// SPDX-License-Identifier: MIT
#ifdef ORCHARD_BOARD_CAPTURE
IOReturn OrchardGP106Qualification::boardOnce(IOPCIDevice *pci,OSData *&captured) {
#else
IOReturn OrchardGP106Qualification::boardOnce(IOPCIDevice *pci) {
#endif
    using namespace orchard::pascal::frame;
    Receipt receipt{};
    if (!board.take(receipt)) return kIOReturnNotReady;
    if (!setProperty("OrchardBoardState","checking")) return kIOReturnNoMemory;
    CapacitySession session{{pci,this,this},binding,powerGeneration};
#ifdef ORCHARD_WORD_REVIEW
    session.wordWindow=&window;
#endif
#ifdef ORCHARD_PMU_STATUS
    orchard::pascal::pmu::Status report{};
#else
    // Allocate before opening the endpoint. The capture target defers the
    // scratch wipe to just after the close checks below.
    session.scratch=static_cast<BoardScratch *>(IOMalloc(sizeof(BoardScratch)));
    if (!session.scratch) {
        setProperty("OrchardBoardState","allocation-failed");
        return kIOReturnNoMemory;
    }
    BoardEvidence report{};
#endif
#ifdef ORCHARD_BOARD_AUDIT
    BoardAudit &audit=session.audit;
    const char *error=readCapacity(session,receipt,report,&audit);
#else
    const char *error=readCapacity(session,receipt,report);
#endif
#ifdef ORCHARD_BOARD_CAPTURE
    if (!error && audit.matched && !audit.fault && audit.drops && audit.closed &&
        audit.restored && audit.released && session.released(receipt))
        captured=OSData::withBytes(session.scratch->bytes,sizeof(BoardScratch));
    volatile uint8_t *wipe=session.scratch->bytes;
    for (unsigned i=0;i<sizeof(BoardScratch);++i) wipe[i]=0;
#endif
#ifndef ORCHARD_PMU_STATUS
    IOFree(session.scratch,sizeof(BoardScratch));
    session.scratch=nullptr;
#endif
#ifdef ORCHARD_BOARD_AUDIT
    if (!error && !session.released(receipt)) {
        audit.released=false;
        error="owner-changed";
    }
    if (error || audit.fault || !audit.drops || !audit.closed || !audit.restored || !audit.released) {
        // Diagnostics only. Never give a failed transaction a release state.
        setProperty("OrchardBoardStep",audit.phase);
        setProperty("OrchardBoardFault",audit.fault ? audit.fault : "outside-window");
        setProperty("OrchardBoardTransaction",error ? error : "incomplete");
        setProperty("OrchardBoardCleanup",audit.cleanup());
#else
    if (error || !session.released(receipt)) {
#endif
        setProperty("OrchardBoardState","read-not-confirmed");
        return kIOReturnIOError;
    }
#ifdef ORCHARD_PMU_STATUS
    if (!orchard_power_reason(report.word) ||
#ifdef ORCHARD_PMU_SETTLE
        !orchard_power_samples(report.word,report.trace) ||
        !setProperty("OrchardPmuTrace",report.trace,32) ||
#endif
        !setProperty("OrchardPmuStatus",report.word,32) ||
        !setProperty("OrchardBoardState","power-observed-and-released"))
        return kIOReturnIOError;
    return kIOReturnSuccess;
#elif defined(ORCHARD_BOARD_CAPTURE)
    if (!captured || !setProperty("OrchardBoardFingerprint",audit.fingerprint,sizeof(audit.fingerprint))) {
        setProperty("OrchardBoardState","copy-unavailable");
        return kIOReturnNoMemory;
    }
    return kIOReturnSuccess;
#else
    const char *state;
    switch (report.state) {
    case BoardStatus::Shadowed: state="shadowed-and-released"; break;
    case BoardStatus::NoHeader: state="no-header-and-released"; break;
    case BoardStatus::Unrecognized:
#ifdef ORCHARD_BOARD_OWNER
        if (!audit.layout || !setProperty("OrchardLayoutRefusal",audit.layout))
            return kIOReturnIOError;
#endif
#ifdef ORCHARD_BOARD_PROOF
#ifdef ORCHARD_BOARD_BRIDGE
#ifdef ORCHARD_BOARD_TRAILER
#ifdef ORCHARD_BOARD_SHAPE
        if (audit.shape &&
            (audit.evidence!=0x1b909cu || !audit.bankProduct ||
             !setProperty("OrchardBoardFootprint",audit.shape,32) ||
             !setProperty("OrchardBankProduct",audit.bankProduct,32) ||
             !setProperty("OrchardInfoDevice",audit.infoDevice,32) ||
             !setProperty("OrchardBoardFingerprint",audit.fingerprint,sizeof(audit.fingerprint)) ||
             (audit.geometry && !setProperty("OrchardPmuGeometry",audit.geometry,32))))
            return kIOReturnIOError;
#endif
        // Keep estimates separate from any accepted layout or engine state.
        if (audit.trailerInit &&
            (audit.evidence!=0x1b909cu || !audit.trailerPower ||
             !setProperty("OrchardTrailerInit",audit.trailerInit,32) ||
             !setProperty("OrchardTrailerCombined",audit.trailerCombined,32) ||
             !setProperty("OrchardTrailerPower",audit.trailerPower,32)))
            return kIOReturnIOError;
#endif
        if ((audit.evidence>>8) && !setProperty("OrchardExtensionReview",audit.evidence>>8,32))
            return kIOReturnIOError;
        if (audit.evidence && !setProperty("OrchardExtensionKind",audit.evidence&0xffu,32))
#else
        if (audit.evidence && !setProperty("OrchardExtensionKind",audit.evidence,32))
#endif
            return kIOReturnIOError;
#endif
        state="unrecognized-and-released";
        break;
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
#endif
}
