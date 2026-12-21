// SPDX-License-Identifier: MIT
#include "gp106_probe_fixture.hpp"
#include "../gpu/gp106/FrameProbe.hpp"
#ifdef ORCHARD_BOARD_CAPTURE
#include <CommonCrypto/CommonDigest.h>
#endif

namespace {
using namespace orchard::pascal::frame;
struct BoardFixture {
#ifdef ORCHARD_BOARD_AUDIT
    BoardAudit detail;
#endif
    IOPCIDevice pci;
    IOService owner;
    IOMapper mapper;
    uint64_t epoch=7;
    Lease lease{epoch,0,0xe0000000,2};
    Device device{pci,owner,mapper,{reinterpret_cast<uintptr_t>(IOMapper::gSystem)},epoch};
    uint32_t &id=pci.bar.pages[0].words[0];
    uint32_t &marker=pci.bar.pages[1].words[0x40c/4];
    uint32_t &shadow=pci.bar.pages[2].words[0x50/4];
#ifdef ORCHARD_PMU_WINDOW
    PState wanted=PState::sufficient;
#endif

    explicit BoardFixture(const Buffer &image) {
        assert(image.size()==sizeof(BoardScratch));
        board_clock::calls=board_clock::back=0;
        board_clock::step=1;
        pci.client=&owner;
        pci.parent=&mapper;
        owner.provider=&pci;
        pci.bar.rom=image.data();
        id=0x136000a1;
        marker=0x100;
    }
#ifdef ORCHARD_BOARD_CAPTURE
    void collect(const Buffer &input,bool expected) {
        static BoardScratch scratch;
        std::memset(scratch.bytes,0x2a,sizeof(scratch));
        pci.bar.scratch=scratch.bytes;
        BoardWindow reader;
        reader.capture=true;
        BoardEvidence report{};
        assert(reader.take(device,lease,scratch,report)==expected);
        assert(reader.audit.matched==expected && bool(reader.audit.fault)!=expected);
        assert(!reader.take(device,lease,scratch,report));
        assert(!mapper.refs && !IOMapper::gSystem->refs);
        for (const auto &p:pci.bar.pages)
            assert(p.acquired==p.unmapped && p.acquired==p.released);
        if (expected) {
            assert(report.state==BoardStatus::Unrecognized && !report.images);
            assert(pci.bar.calls==291 && !reader.audit.trailerPower && !reader.audit.geometry);
            assert(!std::memcmp(input.data(),scratch.bytes,sizeof(scratch)));
            unsigned char digest[32];
            CC_SHA256(input.data(),input.size(),digest);
            assert(!std::memcmp(reader.audit.fingerprint,digest,sizeof(digest)));
            std::memset(scratch.bytes,0,sizeof(scratch));
        }
        for (uint8_t v:scratch.bytes) assert(!v);
    }
#endif
    void check(BoardStatus expected=BoardStatus::None,bool pre=false) {
        static BoardScratch scratch;
#ifdef ORCHARD_PMU_WINDOW
        pci.bar.scratch=scratch.bytes;
#endif
        std::memset(scratch.bytes,0x2a,sizeof(scratch));
        BoardWindow reader;
        BoardEvidence report{BoardStatus::Layout,0x1111,42,true};
        const bool ok=reader.take(device,lease,scratch,report);
        assert(ok==(expected!=BoardStatus::None));
        const auto checks=pci.checks;
        const auto maps=pci.bar.calls;
        assert(!reader.take(device,lease,scratch,report));
#ifdef ORCHARD_BOARD_AUDIT
        detail=reader.audit;
        assert(ok==!detail.fault);
        assert(detail.drops || !ok);
        assert(std::strcmp(detail.phase,"not-entered"));
#endif
        assert(checks==pci.checks && maps==pci.bar.calls && !mapper.refs && !IOMapper::gSystem->refs);
        for (const auto &p:pci.bar.pages)
            assert(p.acquired==p.unmapped && p.acquired==p.released);
        for (uint8_t byte:scratch.bytes) assert(!byte);
        if (!ok) {
            assert(report.version==0x1111 && report.images==42 && report.preos);
            return;
        }
        assert(report.state==expected);
#ifdef ORCHARD_BOARD_TRAILER
        if (detail.trailerInit) {
            assert(expected==BoardStatus::Unrecognized && !report.version && !report.images &&
                   !report.preos && !report.initBlocks && !report.combinedBlocks &&
                   report.power.state==PState::unknown && !report.power.imem && !report.power.dmem);
            assert(maps==295 && detail.evidence==0x1b909c);
            assert(orchard_pmu_report(detail.trailerPower,detail.trailerInit,detail.trailerCombined,true));
            return;
        }
#endif
        if (expected==BoardStatus::Layout) {
            assert(report.version==0x86061234 && report.images==3 && report.preos==pre);
#ifdef ORCHARD_BOOT_LIMITS
            assert(report.initBlocks==(pre ? 0x40009u : 0x50009u));
            assert(report.combinedBlocks==(pre ? 0x140009u : 0u));
#ifdef ORCHARD_PMU_WINDOW
            assert(report.power.state==wanted);
            assert(pp::valid(report.power,report.initBlocks,report.combinedBlocks,pre));
#endif
#endif
        } else {
            assert(!report.version && !report.images && !report.preos);
#ifdef ORCHARD_BOOT_LIMITS
            assert(!report.initBlocks && !report.combinedBlocks);
#ifdef ORCHARD_PMU_WINDOW
            assert(report.power.state==PState::unknown && !report.power.imem && !report.power.dmem);
#endif
#endif
        }
        const unsigned needed=expected==BoardStatus::Initialized ? 2 :
#ifdef ORCHARD_PMU_WINDOW
                              expected==BoardStatus::Layout ? 295 :
#ifdef ORCHARD_BOARD_SHAPE
                              detail.geometry ? 295 :
#endif
#endif
                              expected==BoardStatus::Shadowed ? 3 :
                              expected==BoardStatus::NoHeader ? 4 : 291;
        assert(needed==maps);
    }
};

void checkBoard() {
    IOMapper system;
    IOMapper::gSystem=&system;
    Buffer good=romFixture(0,512,true,true,1);
    good.resize(sizeof(BoardScratch),0xff);
    BoardFixture full(good);
    full.check(BoardStatus::Layout,true);
    const auto steps=board_clock::calls;
    const auto checks=full.pci.checks;
#ifdef ORCHARD_BOARD_AUDIT
    assert(!std::strcmp(full.detail.phase,"observed"));
    constexpr unsigned cut=16384;
    assert(closedPrefix({good.data(),cut}));
    assert(!closedPrefix({nullptr,cut}) && !closedPrefix({good.data(),0}));
    assert(!closedPrefix({good.data(),cut-1}) && !closedPrefix({good.data(),4096}));
    // A second signature inside the prefix may point beyond the cut.
    // The full walker must see that PCIR, even if the prefix parsed alone.
    Buffer split(good);
    const unsigned start=cut-512;
    word(split,start,0xaa55);
    word(split,start+24,512);
    dword(split,cut,0x52494350);
    dword(split,cut+4,0x1c2010de);
    split[cut+20]=0;
    Layout discarded{};
    assert(inspect({split.data(),cut},discarded)==Result::layoutOnly);
    assert(!closedPrefix({split.data(),cut}));
    assert(inspect({split.data(),split.size()},discarded)==Result::ambiguous);
    BoardFixture(split).check(BoardStatus::Unrecognized);
    // No skipped sector can introduce another primary header.
    for (unsigned sector=0;sector<8;++sector) {
        for (const unsigned page:{4u,72u,143u}) {
            Buffer conflict(good);
            image(conflict,page*4096+sector*512,0,1,true,false);
            assert(inspect({conflict.data(),conflict.size()},discarded)==Result::ambiguous);
            BoardFixture other(conflict);
#ifdef ORCHARD_BOARD_MIRROR
            other.check(BoardStatus::Unrecognized);
            assert(!std::strcmp(other.detail.layout,"conflicting-primary"));
#else
            other.check();
            assert(!std::strcmp(other.detail.fault,"extra-header"));
#endif
            for (const unsigned edge:{0u,127u}) {
                BoardFixture moved(good);
                moved.pci.bar.change=148+page;
                moved.pci.bar.changedWord=sector*128+edge;
                moved.check();
                assert(!std::strcmp(moved.detail.fault,"image-changed"));
            }
        }
    }
#ifdef ORCHARD_BOARD_MIRROR
    assert(checks>10000);
#ifdef ORCHARD_BOARD_SPAN
    // UEFI driver with a PCI 3.0 device list, no NVIDIA length override.
    Buffer shared=good;
    image(shared,primary,3,1,false,false);
    const unsigned d=primary+pcir, ids=d+28;
    dword(shared,primary+npde,0);
    word(shared,primary+2,1);
    dword(shared,primary+4,0xef1);
    word(shared,primary+10,0x8664);
    word(shared,primary+22,0x100);
    word(shared,d+6,0x1c02);
    word(shared,d+8,28);
    word(shared,d+10,28);
    shared[d+12]=3;
    word(shared,ids,0x1c02);
    word(shared,ids+2,0x1c20);
    word(shared,ids+4,0);
    auto expect=[&](Buffer data, unsigned at, unsigned value, const char *reason) {
        word(data,at,value);
        const char *why=nullptr;
        Layout out{};
        const auto verdict=inspectBoard({data.data(),data.size()},out,why);
        if (reason) {
            if (!why || std::strcmp(why,reason))
                std::fprintf(stderr,"image field %u: expected %s, got %s\n",at,reason,why ? why : "accepted");
            assert(verdict==Result::wrongDevice && why && !std::strcmp(why,reason));
            assert(!out.images && !out.version);
        } else assert(verdict==Result::layoutOnly && out.images==3 && !why);
    };
    expect(shared,d+14,0,nullptr);
    expect(shared,d+14,0x300,nullptr);
    for (unsigned offset:{2u,26u,29u,0xffffu}) expect(shared,d+8,offset,"efi-list");
    expect(shared,d+4,0x1234,"efi-list");
    expect(shared,d+14,0x200,"efi-list");
    expect(shared,d+12,2,"efi-device");
    expect(shared,ids+2,0x1c21,"efi-list");
    expect(shared,ids,0x1c20,"efi-list");
    expect(shared,primary+22,pcir+32,"efi-list");
    expect(shared,primary+22,512,"efi-list");
    expect(shared,primary+4,1,"efi-list");
    expect(shared,d+8,0,"efi-device");
    expect(shared,pcir+6,0x1c02,"primary-device");
    expect(shared,pcir+14,0,"primary-class");
    expect(shared,d+512+6,0,"extension-device");
    expect(shared,d+512+14,0,"extension-class");
    BoardFixture(shared).check(BoardStatus::Layout,true);
#ifdef ORCHARD_BOARD_PROOF
    // A secondary mismatch may provide evidence, never a usable layout.
    for (unsigned sig:{0x52494350u,0x5344504eu,0x53494752u}) {
        for (unsigned id:{0u,0xffffu,0x1c02u}) {
            Buffer variant=shared;
            dword(variant,d+512,sig);
            word(variant,d+512+6,id);
            const unsigned kind=sig==0x52494350u ? 1 : sig==0x5344504eu ? 2 : 3;
            const unsigned expected=(kind<<6)|0x11|((!id ? 0 : id==0xffff ? 2 : 3)<<2);
            BoardFixture refused(variant);
            refused.check(BoardStatus::Unrecognized);
            assert(refused.detail.evidence==expected);
            assert(!std::strcmp(refused.detail.layout,"extension-unverified"));
            variant[bit]=0;
            checksum(variant,0,primary);
            BoardFixture missing(variant);
            missing.check(BoardStatus::Unrecognized);
            assert(missing.detail.evidence==expected && !std::strcmp(missing.detail.layout,"bit-missing"));
            variant[pcir+6]^=1;
            BoardFixture wrong(variant);
            wrong.check(BoardStatus::Unrecognized);
            assert(!wrong.detail.evidence);
        }
    }
#endif
#endif
#ifdef ORCHARD_BOARD_STEP
    // A matched pair of non-primary NPDS data images can be inspected,
    // but even the exact historical BIOS version must not return a layout.
    {
        Buffer banks=good;
        std::fill(banks.begin()+2*primary+512,banks.end(),0);
        constexpr unsigned first=primary+512, next=first+primary;
        banks[first+npde+10]=0;
        image(banks,next,0xe0,8,true,true);
        for (unsigned base:{first,next}) {
            word(banks,base+pcir+6,0x1c00);
            banks[base+pcir+15]=0;
        }
        dword(banks,version,0x86066200);
        banks[version+4]=1;
        checksum(banks,0,primary);
        auto diagnostic=[](const Buffer &sample,const char *why,uint32_t review=0) {
            Layout out{};
            const orchard::firmware::Bytes input{sample.data(),sample.size()};
            const char *reason=nullptr;
            uint32_t category=0;
            assert(inspect(input,out)==Result::wrongDevice);
            assert(inspectBoard(input,out,reason,&category)!=Result::layoutOnly);
            assert(!out.version && !out.images && !out.devinit.code.bytes);
            assert((category>>8)==review);
            category&=0xff;
            if (category!=0x9c || !reason || std::strcmp(reason,why))
                std::fprintf(stderr,"Expected %s, observed %s (%x)\n",why,reason ? reason : "layout",category);
            assert(category==0x9c && reason && !std::strcmp(reason,why));
        };
        diagnostic(banks,"extension-version-match");
        BoardFixture observed(banks);
        observed.check(BoardStatus::Unrecognized);
        assert(!std::strcmp(observed.detail.layout,"extension-version-match"));
        for (unsigned pos:{0u,4u,6u,13u,15u}) {
            Buffer other=banks;
            other[next+pcir+pos]^=1;
#ifdef ORCHARD_BOARD_BRIDGE
            const uint32_t classification=pos==4 ? 0xbc : pos==6 ? 0x29c :
                                          pos==13 ? 0x49c : 0x9e;
            diagnostic(other,pos ? "extension-version-match" : "image-chain",
                       pos ? classification|0x1800u : 0);
#else
            diagnostic(other,pos ? "extension-chain" : "image-chain");
#endif
        }
#ifdef ORCHARD_BOARD_BRIDGE
        Buffer varied=banks;
        word(varied,next+pcir+6,0x1c20);
        diagnostic(varied,"extension-version-match",0x1a94);
        ++varied[version+4];
        checksum(varied,0,primary);
        diagnostic(varied,"extension-unverified",0xa94);
        dword(varied,falcon,primary*2+directory);
        checksum(varied,0,primary);
        diagnostic(varied,"falcon-table",0xa94);
        varied.resize(next+512);
        diagnostic(varied,"image-chain");
#endif
        Buffer truncated=banks;
        truncated.resize(next+512);
        diagnostic(truncated,"image-chain");
        banks[next+npde+10]=0;
        image(banks,next+primary,0x70,1,true,false);
        dword(banks,next+primary+pcir,0x5344504e);
        dword(banks,next+primary+pcir+4,0);
        banks[next+primary+pcir+15]=0;
        diagnostic(banks,"extension-version-match");
#ifdef ORCHARD_BOARD_TRAILER
        auto observedTrailer=banks;
        constexpr auto tail=next+primary+pcir;
        word(observedTrailer,tail+4,0x10de);
        diagnostic(observedTrailer,"extension-version-match",0x1b90);
        BoardFixture estimate(observedTrailer);
        estimate.check(BoardStatus::Unrecognized);
        assert(estimate.detail.trailerInit==0x40009 && estimate.detail.trailerCombined==0x140009);
#ifdef ORCHARD_BOARD_SHAPE
        constexpr unsigned normal=0x12000000;
        assert(estimate.detail.shape==normal && estimate.detail.bankProduct==0x1c00 &&
               !estimate.detail.geometry && !estimate.detail.infoDevice);
        const unsigned char none[32]{};
        assert(__builtin_memcmp(estimate.detail.fingerprint,none,32));
        for (unsigned v:{1u,2u}) for (unsigned bytes:{24u,25u}) {
            auto info=observedTrailer;
            token(info,0,0,'i',v,bytes,version);
            word(info,version+23,0x1c20);
            checksum(info,0,primary);
            BoardFixture taggedInfo(info);
            taggedInfo.check(BoardStatus::Unrecognized);
            assert(taggedInfo.detail.infoDevice==(v==2 && bytes==25 ? 0x11c20u : 0u));
            assert(__builtin_memcmp(estimate.detail.fingerprint,taggedInfo.detail.fingerprint,32));
        }
        auto altered=observedTrailer;
        altered.back()^=1u;
        BoardFixture padding(altered);
        padding.check(BoardStatus::Unrecognized);
        assert(padding.detail.shape==estimate.detail.shape &&
               __builtin_memcmp(estimate.detail.fingerprint,padding.detail.fingerprint,32));
        BoardFixture identical(observedTrailer);
        identical.check(BoardStatus::Unrecognized);
        assert(!__builtin_memcmp(estimate.detail.fingerprint,identical.detail.fingerprint,32));
        for (unsigned bytes=1;bytes<=3;++bytes) {
            auto partial=observedTrailer;
            word(partial,init+22,60+bytes);
            word(partial,init+26,72+bytes);
            word(partial,first+app+48+520+60,72+bytes);
            dword(partial,first+app+44,124+bytes);
            dword(partial,first+preos+44,124+bytes);
            checksum(partial,0,primary);
            BoardFixture cut(partial);
            cut.check(BoardStatus::Unrecognized);
            assert(cut.detail.shape==(normal|(bytes*85u)) && !cut.detail.geometry &&
                   cut.detail.trailerInit==0x40009 && cut.detail.trailerCombined==0x140009);
            // Neither the reference bytes nor any address may escape.
            diagnostic(partial,"extension-version-match",0x1b90);
        }
        auto tagged=observedTrailer;
#ifdef ORCHARD_BOARD_CAPTURE
        // Same board metadata and estimated bounds, generated bytes.
        auto specimen=observedTrailer;
        token(specimen,0,0,'i',2,25,version);
        word(specimen,version+23,0);
        word(specimen,init+22,62);
        word(specimen,init+26,73);
        word(specimen,first+app+48+520+60,73);
        dword(specimen,first+app+8,60*256+4);
        dword(specimen,first+app+16,60*256);
        dword(specimen,first+app+48+520+48,88*256);
        checksum(specimen,0,primary);
        BoardFixture measured(specimen);
        measured.check(BoardStatus::Unrecognized);
        assert(measured.detail.trailerInit==0x3f0059 && measured.detail.trailerCombined==0x3f0059);
        BoardFixture(specimen).collect(specimen,true);
        BoardFixture(observedTrailer).collect(observedTrailer,false);
        BoardFixture torn(specimen);
        torn.pci.bar.change=291;
        torn.pci.bar.changedWord=1023;
        torn.collect(specimen,false);
        BoardFixture drop(specimen);
        drop.pci.bar.failedDrop=290;
        drop.collect(specimen,false);
        std::puts("GP106 capture: matching image, wrong geometry, last-word tear and release failure tested.");
#endif
        dword(tagged,first+app+8,4);
        BoardFixture relative(tagged);
        relative.check(BoardStatus::Unrecognized);
        assert(relative.detail.shape==(normal|(1u<<16)) &&
               !relative.detail.trailerInit && !relative.detail.trailerPower &&
               (relative.detail.geometry>>28)==5 && (relative.detail.geometry&511));
        assert(!orchard_pmu_report(relative.detail.geometry,0x40009,0x140009,true));
        for (unsigned field=0;field<5;++field) {
            BoardFixture rejected(tagged);
            rejected.pci.bar.pmu[field]=0xbadf5040;
            rejected.check();
            assert(!rejected.detail.geometry && !rejected.detail.shape);
            BoardFixture stopped(tagged);
            stopped.pci.bar.pmu[field]=field==1 ? 2 : 1;
            if (field<4) {
                stopped.check(BoardStatus::Unrecognized);
                assert(stopped.detail.geometry==(field ? 0x20000000u : 0x10000000u));
            } else stopped.check();
        }
        auto overrun=observedTrailer;
        dword(overrun,first+app+48+520+48,65532);
        BoardFixture tooBig(overrun);
        tooBig.check(BoardStatus::Unrecognized);
        assert(tooBig.detail.shape==(normal|(1u<<22)) && !tooBig.detail.trailerInit &&
               tooBig.detail.geometry==relative.detail.geometry);
        for (unsigned i=292;i<=295;++i) {
            BoardFixture unmap(overrun);
            unmap.pci.bar.failedDrop=i;
            unmap.check();
            assert(!unmap.detail.shape && !unmap.detail.bankProduct);
        }
        std::puts("GP106: word tails, virtual tags, DMEM overflow, PMU faults and release failures isolated.");
#endif
        auto refuseSizing=[](const Buffer &bad) {
            Layout out{};
            const char *why=nullptr;
            uint32_t evidence=0;
            TrailerSizing sizes{1,2};
            const orchard::firmware::Bytes input{bad.data(),bad.size()};
            assert(inspectBoard(input,out,why,&evidence,&sizes)!=Result::layoutOnly);
            assert(!out.images && !out.version && !sizes.init && !sizes.combined);
#ifdef ORCHARD_BOARD_SHAPE
            assert(!sizes.shape && !sizes.product);
#endif
        };
        for (unsigned pos:{tail+4,tail+6,tail+13,tail+15,tail+20,next+pcir+6,version,version+4}) {
            auto bad=observedTrailer;
            bad[pos]^=1;
            checksum(bad,0,primary);
            refuseSizing(bad);
        }
        observedTrailer.pop_back();
        refuseSizing(observedTrailer);
#endif
        ++banks[version+4];
        checksum(banks,0,primary);
        diagnostic(banks,"extension-unverified");
        dword(banks,falcon,primary*2+directory);
        checksum(banks,0,primary);
        diagnostic(banks,"falcon-table");
    }
#endif
    // Reject a second E0 record even in an otherwise valid bank.
    Buffer extra=good;
    extra[primary+512+npde+10]=0;
    image(extra,primary*2+512,0xe0,8,true,true);
    BoardFixture extension(extra);
    extension.check(BoardStatus::Unrecognized);
    assert(!std::strcmp(extension.detail.layout,"conflicting-extension"));
    // A sector may point into the next copy. It must not disappear
    // simply because its header sits before a candidate repeat.
    Buffer crossed=good;
    word(crossed,0x10000-512,0xaa55);
    word(crossed,0x10000-512+24,512+pcir);
    for (unsigned i=0x10000;i<crossed.size();++i) crossed[i]=crossed[i-0x10000];
    BoardFixture crossing(crossed);
    crossing.check(BoardStatus::Unrecognized);
    assert(!std::strcmp(crossing.detail.layout,"conflicting-primary"));
    for (const unsigned bank:{0x10000u,0x20000u,0x40000u,0x80000u}) {
        Buffer repeated=good;
        for (unsigned i=bank;i<repeated.size();++i) repeated[i]=repeated[i-bank];
        BoardFixture(repeated).check(BoardStatus::Layout,true);
        BoardFixture moved(repeated);
        moved.pci.bar.change=291;
        moved.pci.bar.changedWord=1;
        moved.check();
        assert(!std::strcmp(moved.detail.fault,"image-changed"));
        for (unsigned offset:{bank+bit,bank+3100,0x8ffffu}) {
            repeated[offset]^=1;
            BoardFixture different(repeated);
            different.check(BoardStatus::Unrecognized);
            assert(!std::strcmp(different.detail.layout,"conflicting-primary"));
            repeated[offset]^=1;
        }
        for (unsigned pos=3200;pos<repeated.size();pos+=bank) repeated[pos]^=1;
        BoardFixture corrupt(repeated);
        corrupt.check(BoardStatus::Unrecognized);
        assert(!std::strcmp(corrupt.detail.layout,"image-checksum"));
    }
    std::puts("GP106: four complete aperture comparisons; conflicts, torn reads and bad checksums refused.");
#else
    // Unused bytes are not evidence of a complete ROM. The second pass
    // compares the entire prefix, plus only the edges beyond that prefix.
    BoardFixture ignored(good);
    ignored.pci.bar.change=152;
    ignored.pci.bar.changedWord=1;
    ignored.check(BoardStatus::Layout,true);
    // All 288 ROM page mappings are still guarded, with fewer groups
    // than the original full-window walk on this short three-image input.
    assert(checks>1688 && checks<2048);
#endif
    BoardFixture dual(good);
    dual.pci.bar.change=148;
    dual.pci.bar.failedDrop=148;
    dual.check();
    assert(!std::strcmp(dual.detail.phase,"rom-compare"));
    assert(!std::strcmp(dual.detail.fault,"image-changed") && !dual.detail.drops);
    dual.detail.closed=dual.detail.restored=dual.detail.released=true;
    assert(!std::strcmp(dual.detail.cleanup(),"mapping-unconfirmed"));
    BoardFixture nonstandard(good);
    nonstandard.shadow=0x100;
    nonstandard.check();
    assert(!std::strcmp(nonstandard.detail.fault,"shadow-unreadable") && nonstandard.detail.drops);
    for (const auto fill:{0,255}) {
        Buffer empty(good);
        std::memset(empty.data(),fill,4);
        BoardFixture unavailable(empty);
        unavailable.check();
        assert(!std::strcmp(unavailable.detail.fault,"empty-header") && unavailable.detail.drops);
    }
#endif
#ifdef ORCHARD_PMU_WINDOW
    for (unsigned i=292;i<=295;++i) {
        BoardFixture fault(good);
        fault.pci.bar.fail=i;
        fault.check();
        BoardFixture unmap(good);
        unmap.pci.bar.failedDrop=i;
        unmap.check();
    }
    for (unsigned i=1;i<=3;++i) {
        BoardFixture f(good);
        f.pci.bar.changeGuard=i;
        f.check();
    }
    for (unsigned i=0;i<5;++i) {
        BoardFixture bad(good);
        bad.pci.bar.pmu[i]=0xbadf5040;
        bad.check();
#ifdef ORCHARD_BOARD_AUDIT
        assert(!std::strcmp(bad.detail.fault,"power-sample"));
#endif
        BoardFixture f(good);
        f.pci.bar.pmu[i]=i==4 ? (19u|(9u<<9)) : i==1 ? 2 : 1;
        f.wanted=i==4 ? PState::tooSmall : i ? PState::occupied : PState::reset;
        f.check(BoardStatus::Layout,true);
    }
#endif
    Buffer simple=romFixture(0,512,true,false,2);
    simple.resize(sizeof(BoardScratch));
    BoardFixture(simple).check(BoardStatus::Layout);
#ifdef ORCHARD_BOOT_LIMITS
    // Valid image metadata but a virtual entry outside the direct boot range.
    auto misplaced=good;
    dword(misplaced,primary+512+preos+8,4);
    checksum(misplaced,primary+512,primary);
    Layout parsed{};
    assert(inspect({misplaced.data(),misplaced.size()},parsed)==Result::layoutOnly);
    BoardFixture(misplaced).check(BoardStatus::Unrecognized);
#endif
    simple.at(300)^=1;
    BoardFixture(simple).check(BoardStatus::Unrecognized);
    simple[1]=0;
    BoardFixture(simple).check(BoardStatus::NoHeader);
    std::memset(simple.data(),0xff,4);
    BoardFixture(simple).check();
    for (unsigned value:{1u,2u,3u,~0u}) {
        BoardFixture f(good);
        f.shadow=value;
        f.check(value==1 ? BoardStatus::Shadowed : BoardStatus::None);
    }
    BoardFixture posted(good);
    posted.marker|=2;
    posted.check(BoardStatus::Initialized);
    for (unsigned i:{1u,2u,3u,4u,5u,147u,148u,290u,291u}) {
        BoardFixture fault(good);
        fault.pci.bar.fail=i;
        fault.check();
        BoardFixture unmap(good);
        unmap.pci.bar.failedDrop=i;
        unmap.check();
#ifdef ORCHARD_BOARD_AUDIT
        assert(!std::strcmp(unmap.detail.fault,"unmap") && !unmap.detail.drops);
        assert(!std::strcmp(fault.detail.fault,"mapping") && fault.detail.drops);
#endif
    }
    for (unsigned i=148;i<=291;++i) {
        BoardFixture change(good);
        change.pci.bar.change=i;
        change.check();
#ifdef ORCHARD_BOARD_AUDIT
        assert(!std::strcmp(change.detail.phase,"rom-compare"));
        assert(!std::strcmp(change.detail.fault,"image-changed") && change.detail.drops);
#endif
    }
    for (unsigned i:{1u,4u,checks/2,checks-2,checks-1,checks}) {
        BoardFixture lost(good);
        lost.pci.loseAt=i;
        lost.check();
        BoardFixture epoch(good);
        epoch.pci.changeAt=i;
        epoch.pci.changeEpoch=&epoch.epoch;
        epoch.check();
    }
    for (unsigned i:{12u,checks/2,checks-2}) {
        for (unsigned j=0;j<3;++j) {
            BoardFixture f(good);
            f.pci.changeAt=i;
            f.pci.changeWord=j==0 ? &f.id : j==1 ? &f.marker : &f.shadow;
            f.check();
        }
    }
    for (unsigned i:{2u,steps/2,steps}) {
        BoardFixture back(good);
        board_clock::back=i;
        back.check();
#ifdef ORCHARD_BOARD_AUDIT
        assert(!std::strcmp(back.detail.fault,"clock-reversed"));
#endif
    }
    BoardFixture slow(good);
    board_clock::step=1000000000;
    slow.check();
#ifdef ORCHARD_BOARD_AUDIT
    assert(!std::strcmp(slow.detail.fault,"deadline"));
#ifdef ORCHARD_ROM_PASSES
    BoardFixture paced(good);
    board_clock::step=3000000000ULL/steps;
    paced.check(BoardStatus::Layout,true);
    assert(board_clock::calls==steps && (steps-1)*board_clock::step>2000000000ULL);
    for (unsigned i:{steps/4,steps*3/4,steps}) {
        BoardFixture interrupted(good);
        board_clock::jumpAt=i;
        interrupted.check();
        board_clock::jumpAt=0;
        assert(!std::strcmp(interrupted.detail.fault,"deadline"));
        const char *phase=i==steps ? "final-check" : i<steps/2 ? "rom-read" : "rom-compare";
        assert(!std::strcmp(interrupted.detail.phase,phase));
    }
    std::puts("GP106 pass budgets: three seconds combined; read, compare and final stalls rejected.");
#endif
    std::puts("GP106 audit: first fault and cleanup retained independently. No device.");
#endif
    IOMapper::gSystem=nullptr;
    std::printf("GP106 ROM: 144 pages twice, 144 changed pages, %u owner checks. Host only.\n",checks);
}
}
