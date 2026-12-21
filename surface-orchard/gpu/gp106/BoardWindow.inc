// SPDX-License-Identifier: MIT
// Only for the optional board reader. There is no ROM-control write,
// user-selected offset or image transfer during the mapping.
bool BoardWindow::take(Device device,Lease lease,BoardScratch &scratch,BoardEvidence &out) {
    static_assert(sizeof(scratch)==0x90000 && sizeof(scratch)%4096==0);
    if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL) || !lease.valid()) return false;
#ifndef ORCHARD_BOARD_AUDIT
    static constexpr BoardAudit audit{};
#endif
    audit.step("ownership");
    uint64_t start=0,prior=0;
    clock_get_uptime(&start);
    prior=start;
#ifdef ORCHARD_ROM_PASSES
#ifndef ORCHARD_BOARD_AUDIT
#error "Pass budgets require the audited board reader"
#endif
    uint64_t passStart=start;
#endif
    Source source{device};
    BoardEvidence report{};
#ifdef ORCHARD_BOARD_TRAILER
    vbios::TrailerSizing sizing{};
#endif
#ifdef ORCHARD_BOARD_AUDIT
    uint32_t prefix=sizeof(scratch);
#endif
#ifdef ORCHARD_PMU_WINDOW
    uint32_t originalMarker=0;
#endif
    auto current=[&]() {
        const auto state=source.state(lease.generation,lease.base);
        uint64_t now=0,elapsed=0;
        clock_get_uptime(&now);
        if (now<prior) return audit.fail("clock-reversed");
        prior=now;
        absolutetime_to_nanoseconds(now-start,&elapsed);
#ifdef ORCHARD_ROM_PASSES
        if (elapsed>=4000000000ULL) return audit.fail("deadline");
        absolutetime_to_nanoseconds(now-passStart,&elapsed);
#endif
        if (elapsed>=2000000000) return audit.fail("deadline");
        if (!state.card || state.power || state.command!=lease.command)
            return audit.fail("device-state");
        return __atomic_load_n(&device.epoch,__ATOMIC_ACQUIRE)==lease.generation ||
               audit.fail("power-generation");
    };
    auto inspectWindow=[&]() {
        if (!current()) return false;
        audit.step("identity");
        const auto id=source.identity();
        if (!id.valid(lease.base) || !current()) return audit.fail("mapping");
        if (Probe::load(id.words)!=0x136000a1 || !current()) return audit.fail("identity");
        audit.step("inventory");
        const auto table=source.table();
        if (!table.valid(lease.base+0x22000) || table.words==id.words || !current())
            return audit.fail("mapping");
        const auto status=table.words+0x40c/4;
        const auto marker=Probe::load(status);
        auto unchanged=[&]() {
            if (!current() || Probe::load(id.words)!=0x136000a1) return audit.fail("identity");
            return Probe::load(status)==marker || audit.fail("marker-changed");
        };
        if (marker==UINT32_MAX || !unchanged()) return audit.fail("marker-unreadable");
#ifdef ORCHARD_PMU_WINDOW
#ifdef ORCHARD_BOARD_SHAPE
        const bool compare=report.state==BoardStatus::Layout || sizing.shape;
#elif defined(ORCHARD_BOARD_TRAILER)
        const bool compare=report.state==BoardStatus::Layout || sizing.init;
#else
        const bool compare=report.state==BoardStatus::Layout;
#endif
        if (!pmu::detail::readable(marker)) return audit.fail("marker-unreadable");
        if (compare && marker!=originalMarker) return audit.fail("marker-changed");
        originalMarker=marker;
#endif
        if (marker&2) {
            report.state=BoardStatus::Initialized;
            return true;
        }
        // The reference reader can disable XVE shadowing. Never do that
        // here: accept only the exact already-disabled value.
        audit.step("shadow");
        const auto control=source.control();
        if (!control.valid(lease.base+0x88000) || control.words==id.words ||
            control.words==table.words || !unchanged()) return audit.fail("mapping");
        const auto reg=control.words+0x50/4;
        const auto shadow=Probe::load(reg);
        auto readable=[&]() {
#ifdef ORCHARD_BOARD_AUDIT
            return (unchanged() && Probe::load(reg)==shadow) || audit.fail("shadow-changed");
#else
            // Keep the original polling path in the pinned readers.
            return unchanged() && Probe::load(reg)==shadow;
#endif
        };
        if (shadow>1 || !readable()) return audit.fail("shadow-unreadable");
#ifdef ORCHARD_PMU_WINDOW
        if (compare) {
            if (shadow) return audit.fail("shadow-changed");
            audit.step("power-controller");
            const auto power=source.power();
            if (!power.valid(lease.base+pmu::page) || power.words==id.words ||
                power.words==table.words || power.words==control.words) return audit.fail("mapping");
            auto read=[&](pmu::Field field,uint32_t &word) {
                if (!readable()) return false;
                word=Probe::load(power.words+uint32_t(field)/4);
                return readable();
            };
#ifdef ORCHARD_BOARD_SHAPE
            if (sizing.shape && !sizing.init)
                return pmu::geometry(read,audit.geometry) || audit.fail("power-sample");
#endif
            return pmu::compare(read,report.initBlocks,report.combinedBlocks,report.preos,report.power) ||
                   audit.fail("power-sample");
        }
#endif
        if (shadow) {
            report.state=BoardStatus::Shadowed;
            return true;
        }

        // Read the same fixed 144 pages twice. Hold only one ROM page
        // alongside the three guard pages. A 32-word group bounds the
        // gap between ownership checks, not the latency of a PCI read.
        uint32_t header=0;
        for (unsigned pass=0;pass<2;++pass) {
#ifdef ORCHARD_ROM_PASSES
            // Only the completed, unmapped first pass earns a new interval.
            // Use the last checked tick: a pause here counts against pass two.
            // The compare, parser, PMU sample and final release share it.
            if (pass==1) passStart=prior;
#endif
            for (uint32_t off=0;off<sizeof(scratch);off+=4096) {
                audit.step(pass ? "rom-compare" : off ? "rom-read" : "rom-header");
                if (!readable()) return false;
                const auto page=source.board(off);
                if (!page.valid(lease.base+0x300000+off) || page.words==id.words ||
                    page.words==table.words || page.words==control.words || !readable())
                    return audit.fail("mapping");
                if (!pass && !off) {
                    header=Probe::load(page.words);
                    if (!header || header==UINT32_MAX) return audit.fail("empty-header");
                    if (!readable() || header!=Probe::load(page.words)) return audit.fail("header-changed");
                    if ((header&0xffff)!=0xaa55) {
                        report.state=BoardStatus::NoHeader;
                        return readable() && audit.drop(source.unmapBoard()) && readable();
                    }
                }
#if defined(ORCHARD_BOARD_AUDIT) && !defined(ORCHARD_BOARD_MIRROR)
                // After a complete PCI image chain, the layout parser can
                // only discover another primary on a sector boundary. Compare
                // both edges of every unused sector; never parse its contents.
                const bool tail=off>=prefix;
                const unsigned count=tail ? 16 : 1024;
                for (unsigned n=0;n<count;++n) {
                    if (!(n%32) && !readable()) return false;
                    const unsigned i=tail ? (n/2)*128+(n%2)*127 : n;
#else
                for (unsigned i=0;i<1024;++i) {
                    if (!(i%32) && !readable()) return false;
#endif
                    const auto word=Probe::load(page.words+i);
#if defined(ORCHARD_BOARD_AUDIT) && !defined(ORCHARD_BOARD_MIRROR)
                    if (tail && !(n%2) && (word&0xffff)==0xaa55)
                        return audit.fail("extra-header");
#endif
                    if (!off && !i && word!=header) return audit.fail("header-changed");
                    for (unsigned j=0;j<4;++j) {
                        auto &byte=scratch.bytes[off+i*4+j];
                        const auto value=uint8_t(word>>(8*j));
                        if (!pass) byte=value;
                        else if (byte!=value) return audit.fail("image-changed");
                    }
                }
                if (!readable() || !audit.drop(source.unmapBoard()) || !readable()) return false;
#if defined(ORCHARD_BOARD_AUDIT) && !defined(ORCHARD_BOARD_MIRROR)
                const uint32_t end=off+4096;
                if (!pass && end<prefix && !(end%16384) &&
                    vbios::closedPrefix({scratch.bytes,end})) prefix=end;
#endif
            }
        }
        return readable();
    };
    bool ok=inspectWindow();
    audit.step("release");
    if (!audit.drop(source.release()) || !ok || !current()) ok=false;
    if (ok && report.state==BoardStatus::None) {
        vbios::Layout layout{};
#ifdef ORCHARD_BOARD_OWNER
#ifdef ORCHARD_BOARD_TRAILER
        const auto verdict=vbios::inspectBoard({scratch.bytes,prefix},layout,audit.layout,&audit.evidence,&sizing);
#ifdef ORCHARD_BOARD_SHAPE
        // Only the complete, twice-observed window, after the BAR release.
        // A local comparison does not approve, retain, or expose the image.
        if (sizing.shape && prefix==sizeof(scratch)) {
#ifdef KERNEL
            SHA256_CTX ctx;
            static_assert(SHA256_DIGEST_LENGTH==sizeof(audit.fingerprint));
            SHA256_Init(&ctx);
            SHA256_Update(&ctx,scratch.bytes,sizeof(scratch));
            SHA256_Final(audit.fingerprint,&ctx);
#else
            static_assert(CC_SHA256_DIGEST_LENGTH==sizeof(audit.fingerprint));
            CC_SHA256(scratch.bytes,sizeof(scratch),audit.fingerprint);
#endif
        }
#endif
#elif defined(ORCHARD_BOARD_PROOF)
        const auto verdict=vbios::inspectBoard({scratch.bytes,prefix},layout,audit.layout,&audit.evidence);
#else
        const auto verdict=vbios::inspectBoard({scratch.bytes,prefix},layout,audit.layout);
#endif
        if (verdict==vbios::Result::layoutOnly)
            audit.layout=layout.primary.offset ? "primary-offset" :
                !layout.version || layout.version==UINT32_MAX ? "version" : "placement";
#elif defined(ORCHARD_BOARD_AUDIT)
        const auto verdict=vbios::inspect({scratch.bytes,prefix},layout);
#else
        const auto verdict=vbios::inspect({scratch.bytes,sizeof(scratch)},layout);
#endif
        if (verdict==vbios::Result::layoutOnly && !layout.primary.offset &&
            layout.version && layout.version!=UINT32_MAX) {
            report={BoardStatus::Layout,layout.version,layout.images,layout.preos.code.bytes!=0};
#ifdef ORCHARD_BOOT_LIMITS
            const auto blocks=[&](bool both) {
                const auto b=vbios::devinit::placement::minimum(layout,both);
                return (b.imem<<16)|b.dmem;
            };
            report.initBlocks=blocks(false);
            if (report.preos) report.combinedBlocks=blocks(true);
            if (!orchard_boot_blocks(report.initBlocks,report.combinedBlocks,report.preos))
                report={BoardStatus::Unrecognized,0,0,false};
#endif
        } else report.state=BoardStatus::Unrecognized;
    }
#ifdef ORCHARD_BOARD_CAPTURE
    if (capture) {
        // Keep the two-pass scratch only until the enclosing transaction
        // verifies PCI close and wipes it. Never reopen BAR0 to survey PMU.
        audit.step("compare-surface");
        if (ok && report.state==BoardStatus::Unrecognized && audit.drops && !audit.fault &&
            captureMatch(prefix,audit.layout,audit.evidence,sizing) && current()) {
            audit.matched=true;
            out=report;
            return true;
        }
        volatile uint8_t *wipe=scratch.bytes;
        for (unsigned i=0;i<sizeof(scratch);++i) wipe[i]=0;
        return audit.fail("surface-image-not-confirmed");
    }
#endif
    volatile uint8_t *clear=scratch.bytes;
    for (unsigned i=0;i<sizeof(scratch);++i) clear[i]=0;
#ifdef ORCHARD_PMU_WINDOW
    // The guard mappings are reacquired; do not keep a ROM page or its
    // bytes around while sampling the power controller.
#ifdef ORCHARD_BOARD_TRAILER
    const bool diagnostic=report.state==BoardStatus::Unrecognized && sizing.init;
    if (diagnostic) {
        report.initBlocks=sizing.init;
        report.combinedBlocks=sizing.combined;
        report.preos=sizing.combined!=0;
    }
#ifdef ORCHARD_BOARD_SHAPE
    const bool measure=report.state==BoardStatus::Unrecognized && sizing.shape;
    if (ok && (report.state==BoardStatus::Layout || measure)) {
#else
    if (ok && (report.state==BoardStatus::Layout || diagnostic)) {
#endif
#else
    if (ok && report.state==BoardStatus::Layout) {
#endif
        audit.step("power-guards");
        ok=inspectWindow();
        audit.step("power-release");
        if (!audit.drop(source.release())) ok=false;
    }
#endif
    audit.step("final-check");
    if (!ok || !current()) return false;
#ifdef ORCHARD_BOARD_TRAILER
#ifdef ORCHARD_BOARD_SHAPE
    if (measure) {
        if (audit.evidence!=0x1b909cu || !sizing.product || bool(audit.geometry)==diagnostic) return false;
        audit.shape=sizing.shape;
        audit.bankProduct=sizing.product;
        audit.infoDevice=sizing.infoDevice;
    }
#endif
    if (diagnostic) {
        if (!pmu::valid(report.power,sizing.init,sizing.combined,report.preos)) return false;
        audit.trailerInit=sizing.init;
        audit.trailerCombined=sizing.combined;
        audit.trailerPower=pmu::encode(report.power);
        // An estimate cannot qualify the image for a later boot operation.
        report={BoardStatus::Unrecognized,0,0,false};
    }
#endif
    audit.step(report.state==BoardStatus::Initialized ? "marker-already-set" : "observed");
    out=report;
    return true;
}
