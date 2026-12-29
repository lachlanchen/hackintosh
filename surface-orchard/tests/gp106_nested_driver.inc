// SPDX-License-Identifier: MIT
// Only the generated image has a catalog entry. No file, firmware or PCI input.
static Buffer syntheticNested() {
    Buffer b=nested::record();
    b.resize(0x90000);
    std::memcpy(b.data()+0x80000,b.data(),0x10000);
    return b;
}
const BankReference orchard::vbios::nestedCatalog=fixturePin(syntheticNested(),0x80000,true);

static void checkNestedDriver() {
    using namespace nested;
    const auto fixture=syntheticNested();
    const orchard::firmware::Bytes rom{fixture.data(),fixture.size()};
    Layout l{};
    assert(inspect(rom,l)==Result::layoutOnly && l.primary.bytes==bank && l.extension.offset==bank);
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
        Trace bad;
        assert(di::replay({b.data(),b.size()},false,first,bad)==di::Result::invalidImage && !bad.count);
    }
    // Check structural failures independently of the catalog mismatch.
    auto reject=[](const Buffer &b) {
        NestedCounts refused{1,1,1,1,1,1};
        assert(!nestedSurvey({b.data(),b.size()},refused) && !refused.codeBlocks && !refused.scriptWords);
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
