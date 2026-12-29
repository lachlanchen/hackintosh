// SPDX-License-Identifier: MIT
// Only the generated image has a catalog entry. No file, firmware or PCI input.
static Buffer syntheticNested() {
    Buffer b=nested::record();
    b.resize(0x90000);
    std::memcpy(b.data()+0x80000,b.data(),0x10000);
    return b;
}
const BankReference orchard::vbios::nestedCatalog=fixturePin(syntheticNested(),0x80000,true);

#ifdef ORCHARD_PMU_SEQUENCE
static void checkStoppedPower(orchard::firmware::Bytes rom,pp::Request job,const Chip &ordinary) {
    auto stopped=[&](Chip &chip,orchard::firmware::Bytes bytes,pp::Request request) {
        pp::Sequence seq;
        const auto result=seq.runStopped(chip,bytes,request);
        const auto calls=chip.calls;
        assert(seq.runStopped(chip,bytes,request).state==PP::refused &&
               seq.run(chip,bytes,request).state==PP::refused && chip.calls==calls);
        return result;
    };
    Chip eligible;
    eligible.control=16;
    eligible.releaseOnReset=true;
    eligible.save=true;
    const auto complete=stopped(eligible,rom,job);
    assert(complete.state==PP::completed && eligible.starts==1 && eligible.clears==1 &&
           eligible.ops==ordinary.ops);

    Chip sticky;
    sticky.control=16;
    sticky.save=true;
    assert(stopped(sticky,rom,job).state==PP::isolated && !sticky.starts);
    unsigned firstWord=0,firstPulse=0;
    for (unsigned i=0;i<eligible.writePoints.size();++i) {
        if (eligible.ops[2*i]==uint32_t(PO::engine) && !firstPulse) firstPulse=eligible.writePoints[i];
        if (eligible.ops[2*i]==uint32_t(PO::instructionMode)) {
            firstWord=eligible.writePoints[i];
            assert(sticky.changes<=i);
            break;
        }
    }
    assert(firstPulse && firstPulse<firstWord);
    // These are not ordinary busy/scrub/error bits. Even otherwise
    // harmless residue after a stopped entry invalidates the handoff.
    const struct { PI field; uint32_t value; } residue[]={
        {PI::idle,0x10000}, {PI::dma,1}, {PI::irq,4}, {PI::externalStatus,1},
        {PI::scratch,1}, {PI::control,2}, {PI::size,config(256,255)}
    };
    for (const auto &pair:residue) {
        Chip late;
        late.control=16;
        late.releaseOnReset=true;
        late.resetFault=pair.field;
        late.resetValue=pair.value;
        assert(stopped(late,rom,job).state==PP::isolated && late.calls<firstWord &&
               !late.starts && !late.clears);
    }
    unsigned stoppedCount=0;
    for (auto point=1u;point<=firstWord;++point) {
        for (auto fault:{Break::fail,Break::vanish,Break::rewind,Break::expire}) {
            Chip broken;
            broken.control=16;
            broken.releaseOnReset=true;
            broken.failAt=point;
            broken.fault=fault;
            const auto r=stopped(broken,rom,job);
            assert(r.state==(broken.changes ? PP::isolated : PP::refused) &&
                   !broken.starts && !broken.clears && broken.calls==point);
            ++stoppedCount;
        }
    }
    for (unsigned i=0;i<15;++i) {
        Chip changed;
        changed.control=16;
        changed.releaseOnReset=true;
        auto input=rom;
        auto test=job;
        switch (i) {
        case 0: changed.control=0; break;
        case 1: changed.control|=2; break;
        case 2: changed.interrupts=16; break;
        case 3: changed.interrupts=4; break;
        case 4: changed.mask=1; break;
        case 5: changed.external=1; break;
        case 6: changed.scratch=2; break;
        case 7: changed.engine=1; break;
        case 8: changed.fault=Break::stuckBusy; break;
        case 9: changed.grants.stall|=pp::pmuUnit; break;
        case 10: changed.grants.nonstall|=pp::pmuUnit; break;
        case 11: test.hwcfg=config(63,89); break;
        case 12: test.preos=true; break;
        case 13: --input.size; break;
        case 14: test.issuedUs=0; break;
        }
        assert(stopped(changed,input,test).state==PP::refused && !changed.changes);
    }
    for (auto reg:{PI::engine,PI::control,PI::dma,PI::idle,PI::size,PI::irq,PI::mask,
                   PI::externalStatus,PI::scratch}) {
        Chip race;
        race.control=16;
        race.releaseOnReset=true;
        race.afterWrite=true;
        race.inject=reg;
        race.substitute=1;
        assert(stopped(race,rom,job).state==PP::isolated && race.replaced &&
               race.replaced<firstPulse && !race.starts);
    }
    Chip replay;
    replay.control=16;
    replay.releaseOnReset=true;
    pp::Sequence used;
    assert(used.run(replay,rom,job).state==PP::refused);
    const auto before=replay.calls;
    assert(used.runStopped(replay,rom,job).state==PP::refused && replay.calls==before && !replay.changes);
    std::printf("Nested stopped entry: same writes after a confirmed reset, %u interruptions, "
                "15 refusals, 9 changes before reset, 7 after. Sticky HALT blocked. Model only.\n",stoppedCount);
}

static void checkNestedPower(orchard::firmware::Bytes rom,const Trace &trace) {
    const pp::Request job{first.generation,first.us,first.hwcfg,false};
    // Replay the observed register pair separately from the artificial
    // idle start. A cleared IRQ is not evidence that the Falcon is idle.
    for (const auto irq:{0u,16u,32u}) {
        Chip held;
        held.control=16;
        held.interrupts=irq;
        const auto result=held.exercise(rom,job);
        assert(result.state==PP::refused && result.transfer==di::Result::stale && !held.changes);
    }
    Chip preos;
    const auto no=preos.exercise(rom);
    assert(no.state==PP::refused && no.transfer==di::Result::missingPreos && !preos.changes);
    sequenceCase(rom,false,0,trace.words);
    Chip good;
    good.save=true;
    assert(good.exercise(rom,job).state==PP::completed && good.starts==1 && good.clears==1);
    assert(good.writePoints.size()*2==good.ops.size());
    unsigned attempts=0,imem=0,dmem=0,tags=0;
    for (unsigned i=0;i<good.writePoints.size();++i) {
        const auto reg=good.ops[2*i];
        if (reg==uint32_t(PO::tag)) ++tags;
        if (reg==uint32_t(PO::instruction)) ++imem;
        if (reg==uint32_t(PO::data)) ++dmem;
        // Cover each control write and both ends of every memory run.
        if ((reg==uint32_t(PO::instruction) || reg==uint32_t(PO::data)) &&
            i && i+1<good.writePoints.size() &&
            good.ops[2*i-2]==reg && good.ops[2*i+2]==reg) continue;
        for (auto fault:{Break::fail,Break::vanish,Break::rewind,Break::expire}) {
            Chip lost;
            lost.failAt=good.writePoints[i];
            lost.fault=fault;
            const auto result=lost.exercise(rom,job);
            assert(lost.calls==lost.failAt && lost.changes==i+1 &&
                   result.state==PP::isolated && result.transfer!=di::Result::traceComplete);
            ++attempts;
        }
    }
    assert(tags==63 && imem==4032 && dmem==5671);
    checkStoppedPower(rom,job,good);
    std::printf("Nested PPWR: 4 clock policies, %u writes with both clocks, %u interruptions. "
                "HALT_INTR and PRE_OS refused before writes. No device.\n",good.changes,attempts);
}
#endif

static void checkNestedDriver() {
    using namespace nested;
    const auto fixture=syntheticNested();
    const orchard::firmware::Bytes rom{fixture.data(),fixture.size()};
    Layout l{};
    assert(inspect(rom,l)==Result::layoutOnly && l.primary.bytes==bank && l.extension.offset==bank);
    assert(nestedFixtureAgrees(rom,nestedCatalog));
    const auto full=fixturePin(fixture,0x90000,true);
    assert(nestedFixtureAgrees(rom,full));
    NestedCounts stats{};
    assert(nestedSurvey(rom,stats) && stats.codeBlocks==63 && stats.initialWords==324 &&
           stats.tableWords==365 && stats.scriptWords==4982 && stats.skippedBytes==60 && stats.finalPadding==40);
    Trace trace;
    assert(di::replay(rom,true,first,trace)==di::Result::missingPreos && !trace.count);
    for (const auto shortfall:{config(62,89),config(63,88)}) {
        trace.sample.hwcfg=shortfall;
        assert(di::replay(rom,false,trace.sample,trace)==di::Result::badPlacement && !trace.count);
    }
    trace.sample=first;
    assert(di::replay(rom,false,first,trace)==di::Result::traceComplete && trace.starts==1 && trace.clears==1);
    const Extent src[]={{nested::data,1296},{table,1460},{script,19928}};
    const unsigned dest[]={0,1296,2816};
    unsigned seen=0,words=0;
    std::vector<unsigned> boundaries;
    for (unsigned i=0;i<trace.count;++i) {
        const auto step=di::Step(trace.words.at(2*i));
        assert(step!=di::Step::data);
        if (step!=di::Step::dataMode) continue;
        assert(seen<3 && trace.words.at(2*i+1)==((1u<<24)|dest[seen]));
        const auto part=src[seen++];
        boundaries.push_back(i+1);
        boundaries.push_back(i+2);
        for (unsigned j=0;j<part.bytes;j+=4) {
            ++i;
            assert(di::Step(trace.words.at(2*i))==di::Step::data);
            const auto word=trace.words.at(2*i+1);
            for (unsigned k=0;k<4;++k) assert(uint8_t(word>>(8*k))==fixture.at(part.offset+j+k));
            ++words;
        }
        boundaries.push_back(i+1);
    }
    assert(seen==3 && words==5671);
#ifdef ORCHARD_VBIOS_NVGPU
    // The upstream C reader uses u32 pointers. Give it aligned mirrors
    // of both complete source words, not zero-filled or packed tails.
    auto aligned=fixture;
    for (unsigned i=1;i<3;++i)
        aligned.insert(aligned.end(),fixture.begin()+src[i].offset,fixture.begin()+src[i].offset+src[i].bytes);
    std::vector<uint32_t> ref(trace.words.size());
    const unsigned n=nvgpu_trace(aligned.data(),bank+app,0,0x90000,0x90000+1460,1458,19925,0,
                                  ref.data(),unsigned(ref.size()));
    assert(n==ref.size() && ref==trace.words);
    std::puts("Nested: every DEVINIT operation matched pinned nvgpu on generated input.");
#endif
#ifdef ORCHARD_PMU_SEQUENCE
    checkNestedPower(rom,trace);
#endif
    for (const auto at:boundaries) for (const auto fault:{Fault::io,Fault::detach,Fault::resize,Fault::oldHalt}) {
        Trace bad;
        bad.capture=false;
        bad.fault=fault;
        bad.spoil=at;
        assert(di::replay(rom,false,first,bad)!=di::Result::traceComplete &&
               bad.count==at && !bad.starts && !bad.clears);
    }
    for (unsigned off=0;off<fixture.size();off+=4096) {
        auto b=fixture;
        b[off+4095]^=1;
        const orchard::firmware::Bytes stale{b.data(),b.size()};
        assert(!nestedFixtureAgrees(stale,nestedCatalog) && !nestedFixtureAgrees(stale,full));
        Trace bad;
        assert(di::replay({b.data(),b.size()},false,first,bad)==di::Result::invalidImage && !bad.count);
    }
    // Check structural failures independently of the catalog mismatch.
    auto reject=[](const Buffer &b) {
        NestedCounts refused{1,1,1,1,1,1};
        assert(!nestedSurvey({b.data(),b.size()},refused) && !refused.codeBlocks && !refused.scriptWords);
        const orchard::firmware::Bytes bad{b.data(),b.size()};
        assert(!nestedFixtureAgrees(bad,nestedCatalog));
        if (b.size()==0x90000)
            for (unsigned span:{0x80000u,0x90000u})
                assert(!nestedFixtureAgrees(bad,fixturePin(b,span,true)));
    };
    auto repair=[](Buffer &b) {
        checksum(b,bit,12);
        checksum(b,0,bank);
        checksum(b,bank,second-bank);
        checksum(b,second,trailer-second);
        checksum(b,trailer,efi-trailer);
        checksum(b,efi,132*512);
        std::memcpy(b.data()+0x80000,b.data(),0x10000);
    };
    unsigned invalid=0;
    for (unsigned off:{pcir+4,pcir+6,pcir+16,pcir+21,npde+6,npde+10,pcir+56,
                       bank+pcir+6,second+pcir+6,second+npde+8,trailer+pcir+6,
                       trailer+pcir+20,efi+2,efi+pcir+6,efi+npde+10,version+23,
                       400u,nested::data+44,nested::data+48,preData+4}) {
        auto b=fixture;
        b.at(off)^=1;
        repair(b);
        reject(b);
        ++invalid;
    }
    for (unsigned off:{table+1458,table+1459,script+19925,script+19926,script+19927}) {
        auto b=fixture;
        b[bit+10]=5;
        token(b,0,4,'X',1,1,off);
        repair(b);
        reject(b);
        ++invalid;
    }
    auto other=directoryFixture(primary,true,1,true);
    other.resize(0x90000);
    std::memcpy(other.data()+0x80000,other.data(),0x10000);
    reject(other);
    for (unsigned size:{0u,0x80000u,0x8ffffu,0x90001u}) {
        auto b=fixture;
        b.resize(size);
        reject(b);
    }
    std::printf("Nested: %u operations, %u data words, %u structural refusals, 144 stale pages, "
                "36 interruptions. No board access.\n",trace.count,words,invalid+5);
}
