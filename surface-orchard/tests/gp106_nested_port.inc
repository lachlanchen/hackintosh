// SPDX-License-Identifier: MIT
// Use the same PCI fixture and word accessors as the ordinary PPWR port.
static void checkPowerPort() {
    IOMapper system;
    IOMapper::gSystem=&system;
    const auto image=syntheticNested();
    const auto prepare=[](PowerRig &r) {
        assert(!r.candidate.stoppedDevinitOnly && r.candidate.preos);
        r.candidate.stoppedDevinitOnly=true;
        r.candidate.preos=false;
        r.chip.control=16;
        r.chip.releaseOnReset=true;
    };
    Words edges,trace;
    unsigned writes=0,refused=0,isolated=0;
    for (unsigned policy=0;policy<4;++policy) {
        PowerRig r(image);
        prepare(r);
        if (!(policy&1)) r.chip.grants.subsystem=PC::leave;
        if (!(policy&2)) r.chip.grants.block=PC::leave;
        Chip expected;
        expected.grants=r.chip.grants;
        expected.save=true;
        auto job=selected;
        job.preos=false;
        assert(expected.exercise(r.candidate.image,job).state==PP::completed);
        const auto out=r.run();
        assert(out.state==PP::completed && out.transfer==di::Result::traceComplete &&
               r.bar.calls==148 && r.trace==expected.ops && r.chip.starts==1 && r.chip.clears==1);
#ifdef ORCHARD_PMU_REFERENCE
        Trace source;
        assert(di::replay(r.candidate.image,false,first,source)==di::Result::traceComplete);
        Words nv(source.words.size()+256);
        const auto n=nvgpu_sequence(source.words.data(),source.words.size(),nv.data(),nv.size(),policy);
        assert(n==r.trace.size() && !std::memcmp(r.trace.data(),nv.data(),n*4));
#endif
        writes+=r.ops;
        edges=r.writeLocks;
        trace=r.trace;
    }
    for (unsigned failure=0;failure<16;++failure) {
        PowerRig r(image);
        prepare(r);
        switch (failure) {
        case 0: r.candidate.stoppedDevinitOnly=false; break;
        case 1: r.candidate.preos=true; break;
        case 2: r.chip.control=0; break;
        case 3: r.chip.interrupts=16; break;
        case 4: r.chip.mask=1; break;
        case 5: r.chip.external=1; break;
        case 6: --r.candidate.image.size; break;
        case 7: ++r.candidate.version; break;
        case 8: r.chip.control|=1; break;
        case 9: r.pci.command|=4; break;
        case 10: r.bar.pages[1].words[0x40c/4]|=2; break;
        case 11: r.candidate.ticket=0; break;
        case 12: ++r.candidate.generation; break;
        case 13: ++r.candidate.hwcfg; break;
        case 14: r.mapper.dedicated=false; break;
        case 15: r.bar.pages[2].words[0x50/4]=1; break;
        }
        assert(r.run().state==PP::refused && !r.ops);
        if (failure<2) assert(!r.bar.calls);
        ++refused;
    }
    Buffer changed=image;
    for (unsigned i=0;i<image.size();i+=4096) {
        const auto pos=i+4095;
        changed[pos]^=1;
        PowerRig r(image);
        prepare(r);
        r.bar.rom=changed.data();
        assert(r.run().state==PP::refused && !r.ops && r.bar.calls==4+i/4096);
        changed[pos]^=1;
        ++refused;
    }
    for (unsigned code=0;code<4;++code) {
        PowerRig r(image);
        prepare(r);
        if (!code) r.chip.releaseOnReset=false;
        else if (code==1) r.chip.resetValue=1;
        else r.fault=code==2 ? 13 : 14;
        assert(r.run().state==PP::isolated && r.chip.starts==unsigned(code==3) && !r.chip.clears);
        ++isolated;
    }
    // Remove the board grant at both ends of each IMEM/DMEM run and
    // before each launch. The selected write itself must not reach BAR0.
    assert(trace.size()==2*edges.size());
    for (unsigned i=0;i<edges.size();++i) {
        const auto reg=trace[2*i];
        const bool memory=reg==uint32_t(PO::instruction) || reg==uint32_t(PO::data);
        if (memory && i && i+1<edges.size() && trace[2*i-2]==reg && trace[2*i+2]==reg) continue;
        if (!memory && reg!=uint32_t(PO::start) && reg!=uint32_t(PO::engine) &&
            reg!=uint32_t(PO::clear)) continue;
        for (unsigned why:{0u,1u,6u,9u}) {
            PowerRig r(image);
            prepare(r);
            r.disruptAt=edges[i];
            r.disruption=why;
            assert(r.run().state==PP::isolated && r.ops==i && r.locks==edges[i]);
            ++isolated;
        }
    }
    IOMapper::gSystem=nullptr;
    std::printf("Nested port: %u bus writes over 4 policies; %u refusals, %u interruptions. No board.\n",
                writes,refused,isolated);
}
