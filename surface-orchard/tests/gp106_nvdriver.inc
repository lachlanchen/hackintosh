// SPDX-License-Identifier: MIT
// Generated inputs only. Compare the GP106 direct writes against the separate
// driver packer's actual staging span, not the size of its scratch buffers.
#if !defined(ORCHARD_BANK_REPLAY) || !defined(ORCHARD_DMEM_WORDS) || defined(KERNEL)
#error "Only the host reference test may run this comparison"
#endif
namespace {
struct Packed {
    uint8_t code[65536], data[65536];
    uint32_t codeSize, dataSize, tableSpan, scriptSpan;
    uint32_t codeSource, dataSource, tableSource, scriptSource;
};
static_assert(sizeof(Packed)==2*65536+32);
extern "C" uint32_t nvdriver_pack(const uint8_t *,size_t,Packed *);

// Reconstruct the words accessed by the register transcript. A DMA hole
// is not an implicit zero on the direct path: track every emitted byte.
struct Writes {
    Buffer code, data, codeWritten, dataWritten;
    unsigned codeEnd=0, dataEnd=0;

    Writes(const uint32_t *steps,size_t n,unsigned imem=1024,unsigned dmem=512)
        : code(imem),data(dmem),codeWritten(imem),dataWritten(dmem) {
        unsigned addr=UINT32_MAX;
        di::Step mode=di::Step::reset;
        assert(!(n%2));
        for (size_t i=0;i<n;i+=2) {
            const auto op=di::Step(steps[i]);
            const uint32_t value=steps[i+1];
            if (op==di::Step::instructionMode || op==di::Step::dataMode) {
                mode=op;
                addr=value&0xffff;
            } else if (op==di::Step::instruction || op==di::Step::data) {
                const bool program=op==di::Step::instruction;
                assert(mode==(program ? di::Step::instructionMode : di::Step::dataMode));
                assert(!(addr&3) && addr+4<=(program ? code.size() : data.size()));
                for (unsigned byte=0;byte<4;++byte,++addr) {
                    auto &written=(program ? codeWritten : dataWritten)[addr];
                    assert(!written);
                    written=true;
                    (program ? code : data)[addr]=uint8_t(value>>(8*byte));
                }
                auto &end=program ? codeEnd : dataEnd;
                if (addr>end) end=addr;
            }
        }
    }
};

#include "gp106_wide.inc"
}

static void compareSurfaceSpans() {
    constexpr unsigned bytes=40960;
    unsigned tested=0, covered=0, contiguous=0;
    for (unsigned origin:{0u,256u,60u*256}) for (unsigned shortCode:{0u,4u,252u})
    for (unsigned hole:{0u,4u,248u,252u,256u,260u,4096u}) {
        // Run the ordinary three readers on the same, unambiguous primary.
        auto b=romFixture(0,0,false,false,0);
        b.resize(bytes);
        word(b,pcir+16,bytes/512);
        wideImage(b,app,origin,shortCode,hole);
        checksum(b,0,bytes);
        const orchard::firmware::Bytes rom{b.data(),b.size()};
        Trace local;
        for (auto hw:{config(62,89),config(63,88)}) {
            local.sample.hwcfg=hw;
            assert(di::replay(rom,false,local.sample,local)==di::Result::badPlacement);
            assert(!local.count);
        }
        local.sample.hwcfg=config(63,89);
        assert(di::replay(rom,false,local.sample,local)==di::Result::traceComplete);
        std::vector<uint32_t> direct(local.words.size());
        assert(nvgpu_trace(b.data(),app,0,512,640,62,73,0,direct.data(),direct.size())==direct.size());
        assert(direct==local.words);
        const Writes own(direct.data(),direct.size(),imemEnd,dmemEnd);
        assert(own.codeEnd==imemEnd && own.dataEnd==dmemEnd);
        Packed dma{};
        assert(nvdriver_pack(b.data(),b.size(),&dma)==1);
        assert(dma.codeSize==imemEnd-origin && dma.dataSize==dmemEnd-(hole/256)*256);
        const unsigned table=dmemEnd-64-76;
        for (unsigned i=0;i<imemEnd;++i) {
            assert(bool(own.codeWritten[i])==(i>=origin));
            if (i>=origin) assert(own.code[i]==dma.code[i]);
        }
        for (unsigned i=0;i<dmemEnd;++i) {
            const bool written=i<table-hole || i>=table;
            assert(bool(own.dataWritten[i])==written);
            if (written) assert(own.data[i]==dma.data[i]);
        }
        // Accessibility is a separate question from scratch content.
        const uint32_t conflicts=(own.codeEnd>dma.codeSize ? uint32_t(codeTransfer) : 0u) |
                                 (own.dataEnd>dma.dataSize ? uint32_t(dataTransfer) : 0u);
        covered+=!conflicts;
        unsigned extra=0;
        for (unsigned i=0;i<table && i<dma.dataSize;++i) {
            if (own.dataWritten[i]) continue;
            assert(!dma.data[i]);
            ++extra;
        }
        const uint32_t flags=conflicts | (extra ? uint32_t(dataGap) : 0u);
        contiguous+=!flags;

        // Compare a Surface-shaped extension, never pass its pointers
        // to a command recorder or return a programming layout.
        auto ext=directoryFixture(primary,false,0,false);
        ext.insert(ext.end()-512,bytes-primary,0);
        word(ext,primary*2+pcir+16,bytes/512);
        wideImage(ext,primary*2+app,origin,shortCode,hole);
        token(ext,0,0,'i',2,25,version);
        checksum(ext,0,primary);
        fullWindow(ext,0x80000);
        const auto pin=fixturePin(ext,0x80000,false);
        const orchard::firmware::Bytes bank{ext.data(),ext.size()};
        SurfaceMinimum m{};
        Layout empty{};
        assert(compareSurfaceBank(bank,pin,m) && m.imem==63 && m.dmem==89 && !m.preos);
        assert(m.conflicts==flags && reviewBank(bank,pin,empty)==Result::ambiguous);
        assert(!empty.primary.bytes && !empty.devinit.boot.bytes);
        ++tested;
    }
    assert(tested==63 && covered==12 && contiguous==3);
    std::printf("63/89 blocks: %u matching direct traces, %u complete staged spans, %u contiguous. Generated only.\n",
                tested,covered,contiguous);
}

static void compareSources() {
    // Equal bytes from a second bank are not evidence of address agreement.
    unsigned matches=0,aliases=0;
    for (unsigned gap:{primary,2*primary,3*primary}) for (bool both:{false,true})
    for (unsigned count=1;count<=5;++count) for (bool publicLast:{false,true})
    for (unsigned mirror=0;mirror<4;++mirror) {
        auto b=directoryFixture(gap,both,0,count>1);
        if (count>2) {
            Buffer extra(b.end()-1024,b.end()-512);
            for (unsigned i=2;i<count;++i) b.insert(b.end()-512,extra.begin(),extra.end());
        }
        const unsigned bank=primary+gap, mem=bank+app+48+512;
        b.at(primary+pcir+21)=publicLast ? 128 : 0;
        token(b,0,0,'i',2,25,version);
        word(b,version+23,0);
        word(b,init+22,62);
        word(b,init+26,73);
        word(b,512+62,0);
        for (unsigned j=73;j<76;++j) b.at(640+j)=0;
        std::memcpy(b.data()+bank+512,b.data()+512,64);
        std::memcpy(b.data()+bank+640,b.data()+640,76);
        dword(b,mem+40,128);
        dword(b,mem+44,512+(mirror&1 ? primary : 0));
        dword(b,mem+48,192);
        dword(b,mem+52,640+(mirror&2 ? primary : 0));
        word(b,mem+60,73);
        checksum(b,0,primary);

        uint32_t nv[25]{},ref[34]{};
        nvgpu_directory(b.data(),unsigned(b.size()),nv);
        vbios_reference(b.data(),unsigned(b.size()),ref);
        Packed other{};
        assert(nvdriver_pack(b.data(),b.size(),&other)==1);
        assert(ref[1]==bank && ref[3]==count+3 && nv[20]==gap);
        assert(nv[0]==ref[14] && nv[0]==other.codeSource && nv[4]==ref[18] && nv[4]==other.dataSource);
        assert(!std::memcmp(nv+21,ref+7,4*sizeof(uint32_t)));
        assert(other.tableSpan==64 && other.scriptSpan==73);
        assert(other.tableSource==512+(mirror&1 ? bank : 0));
        assert(other.scriptSource==640+(mirror&2 ? bank : 0));
        assert(!std::memcmp(other.data+128,b.data()+nv[21],64));
        assert(!std::memcmp(other.data+192,b.data()+nv[23],73));
        const bool different=other.tableSource!=nv[21] || other.scriptSource!=nv[23];
        assert(different==bool(mirror));

        fullWindow(b,0x80000);
        auto pin=fixturePin(b,0x80000,false);
        pin.banks=uint16_t(count);
        const orchard::firmware::Bytes bytes{b.data(),b.size()};
        SurfaceMinimum m{};
        Layout empty{};
        assert(compareSurfaceBank(bytes,pin,m) && m.conflicts==(different ? uint32_t(sourcePointers) : 0u));
        assert(reviewBank(bytes,pin,empty)==Result::ambiguous && !empty.primary.bytes);
        if (different) ++aliases; else ++matches;
    }
    assert(matches==60 && aliases==180);
    std::printf("DEVINIT sources: %u agreements and %u identical-byte aliases detected. Generated only.\n",
                matches,aliases);
}

static void compareNestedTransfer() {
    const auto b=nested::record();
    uint32_t nv[25]{},ref[34]{};
    nvgpu_directory(b.data(),unsigned(b.size()),nv);
    vbios_reference(b.data(),unsigned(b.size()),ref);
    Packed dma{};
    assert(nvdriver_pack(b.data(),b.size(),&dma)==1);
    assert(nv[0]==ref[14] && nv[0]==dma.codeSource && nv[4]==ref[18] && nv[4]==dma.dataSource);
    assert(nv[4]==nested::data && nv[5]==1296 && nv[18]==1296 && nv[19]==2816);
    assert(nv[20]==132*512 && !std::memcmp(nv+21,ref+7,4*sizeof(uint32_t)));
    assert(nv[21]==dma.tableSource && nv[22]==1458 && dma.tableSpan==1520);
    assert(nv[23]==dma.scriptSource && nv[24]==19925 && dma.scriptSpan==19925);
    assert(dma.codeSize==imemEnd && dma.dataSize==dmemEnd);

    // A second, synthetic single-image envelope supplies the identical
    // sections to Orchard's normal replay. The nested image stays refused.
    Trace local;
    local.sample.hwcfg=config(63,89);
    assert(di::replay({b.data(),b.size()},false,local.sample,local)==di::Result::invalidImage);
    assert(!local.count);
    auto single=b;
    single.resize(nested::efi);
    dword(single,npde,0);
    single[pcir+21]=128;
    checksum(single,0,unsigned(single.size()));
    assert(di::replay({single.data(),single.size()},false,local.sample,local)==di::Result::traceComplete);
    const Writes own(local.words.data(),local.words.size(),imemEnd,dmemEnd);
    assert(own.dataEnd==22744 && own.codeEnd==imemEnd);

    // The GP106 reference casts its input to u32*. Give it aligned
    // sources with explicit known tails, never an unaligned pointer.
    for (bool adjacent:{false,true}) {
        auto copy=b;
        constexpr unsigned a=0x60000, s=0x61000;
        std::memcpy(copy.data()+a,b.data()+nv[21],nv[22]+(adjacent ? 2 : 0));
        std::memcpy(copy.data()+s,b.data()+nv[23],nv[24]+(adjacent ? 3 : 0));
        std::vector<uint32_t> words(local.words.size());
        assert(nvgpu_trace(copy.data(),nested::bank+app,0,a,s,nv[22],nv[24],0,words.data(),words.size())==words.size());
        assert((words==local.words)==!adjacent);
        const Writes direct(words.data(),words.size(),imemEnd,dmemEnd);
        assert(own.code==direct.code && own.dataWritten==direct.dataWritten);
        if (adjacent) {
            // Reference needed aligned copies. Exercise the original
            // unaligned fixture offsets and compare every address as well.
            Layout layout{};
            layout.primary={0,nested::bank};
            layout.devinit.data={nv[4],nv[5]};
            layout.tables={nv[21],nv[22]};
            layout.scripts={nv[23],nv[24]};
            layout.tableBase=nv[18];
            layout.scriptBase=nv[19];
            Buffer seen(dmemEnd);
            assert(di::directWords({b.data(),b.size()},layout,dmemEnd,[&](unsigned dst,uint32_t value) {
                for (unsigned j=0;j<4;++j) {
                    assert(!seen.at(dst+j) && direct.dataWritten.at(dst+j));
                    assert(direct.data.at(dst+j)==uint8_t(value>>(8*j)));
                    seen[dst+j]=1;
                }
                return true;
            }));
            for (unsigned i=0;i<dmemEnd;++i)
                assert(bool(seen[i])==(i>=nv[18] && direct.dataWritten[i]));
        }
        unsigned differences=0;
        for (unsigned i=0;i<dmemEnd;++i) {
            const bool gap=i>=2756 && i<2816;
            const bool tail=(i>=2754 && i<2756) || (i>=22741 && i<22744);
            assert(bool(own.dataWritten[i])==(!gap && i<22744));
            if (own.data[i]!=direct.data[i]) {
                assert(adjacent && tail);
                ++differences;
            }
            if (own.dataWritten[i] && !tail) assert(own.data[i]==dma.data[i]);
        }
        assert(differences==(adjacent ? 5u : 0u));
    }
    std::puts("Nested GP106: sources agree; direct writes skip 60 internal bytes; five tail bytes depend on padding.");
    std::puts("Direct table and script words: unaligned sources agree with GP106 reference addresses and bytes.");
}

static void comparePacks() {
    compareNestedTransfer();
    compareSources();
    compareSurfaceSpans();
    unsigned total=0,same=0;
    for (unsigned gap:{0u,4096u,8192u}) for (unsigned n:{0u,1u,31u,60u})
    for (unsigned changes=0;changes<16;++changes) {
        auto b=romFixture(0,gap,false,false,n);
        const unsigned bank=gap ? primary+gap : 0, base=bank+app;
        const unsigned mem=base+48+512+4*(n+n%7);
        // Contiguous DMEM and zero-based IMEM permit all three loaders
        // to describe the same transfer. Preserve both real tail lengths.
        dword(b,base+8,4);
        dword(b,base+16,0);
        word(b,init+22,62);
        word(b,init+26,73);
        dword(b,mem+40,128);
        dword(b,mem+44,(gap ? primary : 0)+512);
        dword(b,mem+48,192);
        dword(b,mem+52,640);
        word(b,mem+60,73);
        word(b,bank+512+62,changes&1 ? 0xabc1 : 0);
        for (unsigned j=73;j<76;++j) b.at(640+j)=changes&2 ? uint8_t(j) : 0;
        b.at(mem+7)=2;
        dword(b,mem+16,3);
        dword(b,mem+20,96);
        dword(b,mem+104,changes&4 ? 0x12345678 : 0);
        // A pointer disagreement must not be mistaken for zero padding.
        if (changes&8) dword(b,mem+52,644);
        checksum(b,0,primary);

        Trace local;
        assert(di::replay({b.data(),b.size()},false,first,local)==di::Result::traceComplete);
        uint32_t upstream[2048]{};
        const auto used=nvgpu_trace(b.data(),base,0,bank+512,640,62,73,0,upstream,2048);
        assert(used==local.words.size());
        const Writes own(local.words.data(),local.words.size()),nv(upstream,used);
        Packed other{};
        assert(nvdriver_pack(b.data(),b.size(),&other)==1);
        assert(other.codeSize==(n ? 768u : 512u) && other.dataSize==512 &&
               other.tableSpan==64 && other.scriptSpan==73);
        assert(own.codeEnd==other.codeSize && nv.codeEnd==own.codeEnd &&
               own.dataEnd==268 && nv.dataEnd==own.dataEnd);
        for (unsigned i=0;i<own.codeEnd;++i)
            assert(own.codeWritten[i] && nv.codeWritten[i] &&
                   nv.code[i]==own.code[i] && own.code[i]==other.code[i]);
        unsigned c=0,rust=0;
        for (unsigned i=0;i<own.dataEnd;++i) {
            assert(own.dataWritten[i] && nv.dataWritten[i]);
            if (own.data[i]!=nv.data[i]) {
                assert((i>=190 && i<192) || i>=265);
                c|=i<192 ? 1 : 2;
            }
            if (own.data[i]!=other.data[i]) {
                if (i>=190 && i<192) rust|=1;
                else if (i>=104 && i<108) rust|=4;
                else { assert(i>=192 && i<265); rust|=8; }
            }
        }
        assert(c==(changes&3) && rust==(changes&13));
        same+=!c && !rust;
        ++total;
    }
    assert(total==192 && same==12);
    std::printf("DEVINIT pack: %u matching direct spans, %u controlled conflicts. No GPU access.\n",
                same,total-same);

    // These separate fixtures have the Surface identity disagreement.
    // They must not yield a layout, even on clean packing. Compare the
    // private reader's concern bits with the reference transfer lengths.
    for (unsigned flags=0;flags<128;++flags) {
        auto b=directoryFixture(primary,false,0,false);
        const unsigned base=primary*2+app,mem=base+48+512;
        token(b,0,0,'i',2,25,version);
        word(b,version+23,0);
        word(b,init+22,62);
        word(b,init+26,73);
        word(b,512+62,flags&tableTail ? 0x4321 : 0);
        for (unsigned j=73;j<76;++j) b.at(640+j)=flags&scriptTail ? uint8_t(j) : 0;
        const unsigned origin=flags&codeTransfer ? 256 : 0;
        dword(b,base+8,origin+4);
        dword(b,base+16,origin);
        b.at(mem+7)=2;
        dword(b,mem+16,3);
        dword(b,mem+20,96);
        dword(b,mem+104,flags&bootStatus ? 77 : 0);
        const unsigned table=flags&dataTransfer ? 384 : 128;
        const unsigned script=table+(flags&tableSpan ? 68 : 64);
        dword(b,mem+40,table);
        dword(b,mem+44,512);
        dword(b,mem+48,script);
        dword(b,mem+52,flags&sourcePointers ? 644 : 640);
        word(b,mem+60,73);
        checksum(b,0,primary);
        Packed packed{};
        assert(nvdriver_pack(b.data(),b.size(),&packed)==1);
        assert(bool(flags&dataTransfer)==(packed.dataSize<script+73));
        assert(bool(flags&codeTransfer)==(packed.codeSize<origin+512));
        assert(bool(flags&tableSpan)==(packed.tableSpan!=64));
        fullWindow(b,0x90000);
        const auto pin=fixturePin(b,0x90000,false);
        const orchard::firmware::Bytes rom{b.data(),b.size()};
        SurfaceMinimum m{};
        Layout empty{};
        const auto expected=flags | (table>128 ? uint32_t(dataGap) : 0u);
        assert(compareSurfaceBank(rom,pin,m) && m.conflicts==expected);
        assert(reviewBank(rom,pin,empty)==Result::ambiguous && !empty.primary.bytes);
    }
    std::puts("Surface pack: 128 concern combinations, including short transfer spans. No layouts.");
}
