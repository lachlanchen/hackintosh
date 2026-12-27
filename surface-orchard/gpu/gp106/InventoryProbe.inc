// SPDX-License-Identifier: MIT
// Included by FrameProbe.cpp only in the separate inventory build.
bool InventoryProbe::take(Device device,Lease lease,Survey &out) {
    if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL) || !lease.valid()) return false;
#ifdef ORCHARD_PMU_POST
    if (lease.command!=0x402 || !device.fence || !device.fence->intact()) return false;
#ifdef ORCHARD_COLD_COPY
    if (!(device.fence->expectedMarker()&2)) return false;
#endif
#endif
    Source source{device};
#ifdef ORCHARD_PMU_FENCED
    WindowBudget timeLeft;
#endif
    auto current=[&]() {
#ifdef ORCHARD_PMU_FENCED
        auto c=source.state(lease.generation,lease.base,lease.command,timeLeft);
        if (!timeLeft()) return false;
#else
        auto c=source.state(lease.generation,lease.base);
#endif
        return c.card && !c.power && c.command==lease.command;
    };
    if (!current()) return false;
    Survey r{};
    auto read=[&]() {
        const auto id=source.identity();
        if (!id.valid(lease.base) || !current()) return false;
        const auto boot=Probe::load(id.words);
        if (boot!=0x136000a1 || !current()) return false;
        const auto table=source.table();
        if (!table.valid(lease.base+0x22000) || table.words==id.words ||
            !current() || Probe::load(id.words)!=boot || !current()) return false;
        const auto status=table.words+0x40c/4;
        const auto marker=Probe::load(status);
#ifdef ORCHARD_PMU_POST
        if (!(marker&2) || marker!=device.fence->expectedMarker()) return false;
#endif
#ifdef ORCHARD_ENGINE_PATHS
        using namespace copy::status;
        uint32_t mc=0,pb=0;
        auto stable=[&]() {
#ifdef ORCHARD_PMU_POST
            // Polling left both pending words and both routes clear.
            if (Probe::load(id.words+mcStall/4) || Probe::load(id.words+mcNonstall/4) ||
                Probe::load(id.words+0x140/4) || Probe::load(id.words+0x144/4)) return false;
#endif
            return !r.paths || (Probe::load(id.words+mcEnable/4)==mc &&
                                Probe::load(id.words+mcPb/4)==pb);
        };
#endif
        auto unchanged=[&]() {
            return current() && Probe::load(id.words)==boot && current() &&
#ifdef ORCHARD_ENGINE_PATHS
                   stable() &&
#endif
                   Probe::load(status)==marker && current();
        };
        if (marker==UINT32_MAX || !unchanged()) return false;
        if (!(marker&2)) {
            r.state=Observation::NeedsInit;
            return true;
        }

#ifdef ORCHARD_ENGINE_PATHS
        // Same read-only identity page. No access to PFIFO, interrupts
        // or the CE apertures, even if every enable bit happens to be set.
        mc=Probe::load(id.words+mcEnable/4);
        pb=Probe::load(id.words+mcPb/4);
        r.paths=paths::common(mc,pb);
        if (!r.paths || !stable()) return false;
        if (!(mc&paths::memory)) {
            r.state=Observation::UnknownTable;
            return unchanged();
        }
#endif
        // Check configuration and identity between groups of eight reads.
        // Compare in place on the second pass to limit kernel stack use.
#ifdef ORCHARD_PMU_POST
        auto &words=r.post.devices;
#else
        uint32_t words[top::entries];
#endif
        for (unsigned pass=0;pass<2;++pass) {
            for (unsigned i=0;i<top::entries;++i) {
                const auto w=Probe::load(table.words+0x700/4+i);
                if (w==UINT32_MAX || (pass && w!=words[i])) return false;
                if (!pass) words[i]=w;
                if (i%8==7 && !unchanged()) return false;
            }
        }
        top::Inventory engines{};
        if (!top::parse(words,engines)) {
#ifdef ORCHARD_PMU_POST
            r.post={};
#endif
            r.state=Observation::UnknownTable;
            return unchanged();
        }
        r.present=engines.present;
#ifdef ORCHARD_ENGINE_PATHS
        r.paths|=paths::engines(mc,words,engines);
        if (!orchard_paths_valid(r.paths,r.present)) return false;
#endif
        for (unsigned i=0;i<top::copies;++i) {
            if ((engines.present&(1u<<i)) && !(engines.shared&(1u<<engines.copy[i].list)))
                r.unshared|=1u<<i;
        }
        if (!unchanged()) return false;
#ifdef ORCHARD_COLD_COPY
        const auto pfb=source.inventorySize();
#else
        const auto pfb=source.size();
#endif
        if (!pfb.valid(lease.base+sizePage) || pfb.words==id.words ||
            pfb.words==table.words || !unchanged()) return false;
        const auto size=pfb.words+(sizeOffset-sizePage)/4;
        r.size.first={lease.generation,lease.previous+1,boot,Probe::load(size)};
        if (!unchanged()) return false;
        r.size.second={lease.generation,lease.previous+2,boot,Probe::load(size)};
        Capacity checked{};
        if (!unchanged() || !capacity(r.size.first,r.size.second,checked)) return false;
#ifdef ORCHARD_PMU_POST
        // Only a complete observation can be compared on a later open.
        // The owner adds the mapper and time after parking PCI.
        r.post.generation=lease.generation;
        r.post.ordinal=r.size.second.ordinal;
        r.post.base=lease.base;
        r.post.boot0=boot;
        r.post.sizeWord=r.size.second.sizeWord;
        r.post.posted=marker;
        r.post.mc=mc;
        r.post.pb=pb;
#endif
        r.state=Observation::Complete;
        return true;
    };
    const bool ok=read();
    if (!source.release() || !ok || !current()) return false;
    out=r;
    return true;
}
