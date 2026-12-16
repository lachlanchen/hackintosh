// SPDX-License-Identifier: MIT
// Only for the optional board reader. There is no ROM-control write,
// user-selected offset or transfer of the image to a caller.
bool BoardWindow::take(Device device,Lease lease,BoardScratch &scratch,BoardEvidence &out) {
    static_assert(sizeof(scratch)==0x90000 && sizeof(scratch)%4096==0);
    if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL) || !lease.valid()) return false;
    uint64_t start=0,prior=0;
    clock_get_uptime(&start);
    prior=start;
    Source source{device};
    BoardEvidence report{};
#ifdef ORCHARD_PMU_WINDOW
    uint32_t originalMarker=0;
#endif
    auto current=[&]() {
        const auto state=source.state(lease.generation,lease.base);
        uint64_t now=0,elapsed=0;
        clock_get_uptime(&now);
        if (now<prior) return false;
        prior=now;
        absolutetime_to_nanoseconds(now-start,&elapsed);
        return elapsed<2000000000 && state.card && !state.power && state.command==lease.command &&
               __atomic_load_n(&device.epoch,__ATOMIC_ACQUIRE)==lease.generation;
    };
    auto inspectWindow=[&]() {
        if (!current()) return false;
        const auto id=source.identity();
        if (!id.valid(lease.base) || !current() || Probe::load(id.words)!=0x136000a1 || !current())
            return false;
        const auto table=source.table();
        if (!table.valid(lease.base+0x22000) || table.words==id.words || !current()) return false;
        const auto status=table.words+0x40c/4;
        const auto marker=Probe::load(status);
        auto unchanged=[&]() {
            return current() && Probe::load(id.words)==0x136000a1 && Probe::load(status)==marker;
        };
        if (marker==UINT32_MAX || !unchanged()) return false;
#ifdef ORCHARD_PMU_WINDOW
        const bool compare=report.state==BoardStatus::Layout;
        if (!pmu::detail::readable(marker) || (compare && marker!=originalMarker)) return false;
        originalMarker=marker;
#endif
        if (marker&2) {
            report.state=BoardStatus::Initialized;
            return true;
        }
        // The reference reader can disable XVE shadowing. Never do that
        // here: accept only the exact already-disabled value.
        const auto control=source.control();
        if (!control.valid(lease.base+0x88000) || control.words==id.words ||
            control.words==table.words || !unchanged()) return false;
        const auto reg=control.words+0x50/4;
        const auto shadow=Probe::load(reg);
        auto readable=[&]() {
            return unchanged() && Probe::load(reg)==shadow;
        };
        if (shadow>1 || !readable()) return false;
#ifdef ORCHARD_PMU_WINDOW
        if (compare) {
            if (shadow) return false;
            const auto power=source.power();
            if (!power.valid(lease.base+pmu::page) || power.words==id.words ||
                power.words==table.words || power.words==control.words) return false;
            auto read=[&](pmu::Field field,uint32_t &word) {
                if (!readable()) return false;
                word=Probe::load(power.words+uint32_t(field)/4);
                return readable();
            };
            return pmu::compare(read,report.initBlocks,report.combinedBlocks,report.preos,report.power);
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
            for (uint32_t off=0;off<sizeof(scratch);off+=4096) {
                if (!readable()) return false;
                const auto page=source.board(off);
                if (!page.valid(lease.base+0x300000+off) || page.words==id.words ||
                    page.words==table.words || page.words==control.words || !readable()) return false;
                if (!pass && !off) {
                    header=Probe::load(page.words);
                    if (!header || header==UINT32_MAX || !readable() || header!=Probe::load(page.words))
                        return false;
                    if ((header&0xffff)!=0xaa55) {
                        report.state=BoardStatus::NoHeader;
                        return readable() && source.unmapBoard() && readable();
                    }
                }
                for (unsigned i=0;i<1024;++i) {
                    if (!(i%32) && !readable()) return false;
                    const auto word=Probe::load(page.words+i);
                    if (!off && !i && word!=header) return false;
                    for (unsigned j=0;j<4;++j) {
                        auto &byte=scratch.bytes[off+i*4+j];
                        const auto value=uint8_t(word>>(8*j));
                        if (!pass) byte=value;
                        else if (byte!=value) return false;
                    }
                }
                if (!readable() || !source.unmapBoard() || !readable()) return false;
            }
        }
        return readable();
    };
    bool ok=inspectWindow();
    if (!source.release() || !ok || !current()) ok=false;
    if (ok && report.state==BoardStatus::None) {
        vbios::Layout layout{};
        const auto verdict=vbios::inspect({scratch.bytes,sizeof(scratch)},layout);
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
    volatile uint8_t *clear=scratch.bytes;
    for (unsigned i=0;i<sizeof(scratch);++i) clear[i]=0;
#ifdef ORCHARD_PMU_WINDOW
    // The guard mappings are reacquired; do not keep a ROM page or its
    // bytes around while sampling the power controller.
    if (ok && report.state==BoardStatus::Layout) {
        ok=inspectWindow();
        if (!source.release()) ok=false;
    }
#endif
    if (!ok || !current()) return false;
    out=report;
    return true;
}
