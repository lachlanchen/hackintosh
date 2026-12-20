// Only generated images enter these two upstream parsers. Deliberately
// distinguish a directory hit from agreement about its payloads.
static Buffer directoryFixture(unsigned gap, bool both, unsigned n, bool repeated) {
    assert(gap >= primary && gap % 512 == 0);
    auto b=romFixture(0,gap,false,both,n);
    const unsigned bank=primary+gap;
    const unsigned trailer=bank+primary+(repeated ? 512 : 0);
    b.resize(trailer+512);
    // EFI: public span for pointer correction, private span to next header.
    word(b,primary+2,gap/512);
    dword(b,primary+4,0xef1);
    word(b,primary+10,0x8664);
    word(b,primary+22,128);
    dword(b,primary+npde,0x4544504e);
    word(b,primary+npde+8,gap/512);
    word(b,init+20,512);
    std::memcpy(b.data()+512,b.data()+bank+512,64);
    // The direct offsets in the EFI image are not descriptors. Force
    // nvgpu to consult the extended address for each actual descriptor.
    dword(b,primary+app,2);
    if (both) dword(b,primary+preos,2);
    b.at(bank+pcir+21)=0;
    auto auxiliary=[&](unsigned pos,bool end) {
        if (pos!=bank) image(b,pos,end ? 0x70 : 0xe0,1,end,false);
        word(b,pos,0x4e56);
        dword(b,pos+pcir,0x5344504e);
        word(b,pos+pcir+6,end ? 0 : 0x1c00);
        b.at(pos+pcir+15)=0;
    };
    auxiliary(bank,false);
    if (repeated) auxiliary(bank+primary,false);
    auxiliary(trailer,true);
    dword(b,version,0x86066200);
    b.at(version+4)=1;
    checksum(b,0,primary);
    return b;
}

#ifdef ORCHARD_BANK_REPLAY
static void fullWindow(Buffer &b,unsigned span) {
    assert(b.size()<=span && (span==0x80000 || span==0x90000));
    b.resize(0x90000);
    if (span<b.size()) std::memcpy(b.data()+span,b.data(),b.size()-span);
}
#endif
static BankReference fixturePin(const Buffer &b,unsigned span,bool repeat) {
    assert(b.size()==0x90000);
    BankReference pin{span,0x1c00,uint16_t(1+repeat),{}};
    assert(CC_SHA256(b.data(),span,pin.digest));
    return pin;
}

#ifdef ORCHARD_BANK_REPLAY
static void checkBiosData() {
    constexpr unsigned bios=400;
    constexpr uint64_t label=0x8606620001ULL;
    unsigned passed=0,refused=0;
    for (unsigned rev:{1u,2u}) for (unsigned span:{0x80000u,0x90000u}) {
        auto b=directoryFixture(primary,true,0,false);
        // No 'B' at all: an 'i' version alone is not an nvgpu reading.
        assert(!nvgpu_version(b.data(),unsigned(b.size())));
        b.at(bit+10)=4;
        token(b,0,3,'B',rev,rev==1 ? 22 : 33,bios);
        std::memcpy(b.data()+bios,b.data()+version,5);
        checksum(b,bit,12);
        checksum(b,0,primary);
        assert(nvgpu_version(b.data(),unsigned(b.size()))==label);
        auto check=[&](Buffer image,bool ok) {
            checksum(image,bit,12);
            checksum(image,0,primary);
            fullWindow(image,span);
            const auto pin=fixturePin(image,span,false);
            Layout l{};
            const auto verdict=reviewBank({image.data(),image.size()},pin,l);
            if (ok) {
                assert(verdict==Result::layoutOnly && (uint64_t(l.version)<<8 | l.oem)==label);
                ++passed;
            } else {
                assert(verdict==Result::ambiguous && !l.primary.bytes && !l.devinit.boot.bytes);
                ++refused;
            }
#ifdef ORCHARD_DMEM_WORDS
            // Repeat with the zero product and 2/1-byte tails seen on
            // One. Even a match here must never supply a programming layout.
            token(image,0,0,'i',2,25,version);
            word(image,version+23,0);
            word(image,init+22,62);
            word(image,init+26,73);
            word(image,2*primary+app+48+512+60,73);
            checksum(image,0,primary);
            image.resize(span);
            fullWindow(image,span);
            const auto surface=fixturePin(image,span,false);
            const orchard::firmware::Bytes bytes{image.data(),image.size()};
            SurfaceMinimum m{};
            assert(reviewBank(bytes,surface,l)==Result::ambiguous && !l.devinit.boot.bytes);
            assert(compareSurfaceBank(bytes,surface,m)==ok);
            assert(bool(m.imem && m.dmem)==ok);
#endif
        };
        check(b,true);
        for (unsigned i=0;i<40;++i) {
            auto bad=b;
            bad.at(bios+i/8)^=uint8_t(1u<<(i%8));
            checksum(bad,0,primary);
            assert(nvgpu_version(bad.data(),unsigned(bad.size()))!=label);
            check(bad,false);
        }
        // Do not call the unbounded reference on malformed input.
        for (unsigned size=0;size<22;++size) {
            auto bad=b;
            token(bad,0,3,'B',rev,size,bios);
            check(bad,false);
        }
        for (unsigned other:{0u,3u,255u}) {
            auto bad=b;
            token(bad,0,3,'B',other,33,bios);
            check(bad,false);
        }
        for (unsigned ptr:{0u,version,primary-21,primary,primary+512,65535u}) {
            auto bad=b;
            token(bad,0,3,'B',rev,22,ptr);
            check(bad,false);
        }
        auto duplicate=b;
        duplicate.at(bit+10)=5;
        std::memcpy(duplicate.data()+bios+48,b.data()+bios,33);
        token(duplicate,0,4,'B',rev,33,bios+48);
        check(duplicate,false);
    }
    std::printf("NVIDIA BIOSDATA: %u agreements, %u changed or ambiguous records refused.\n",passed,refused);
}

static void checkBankBoundaries() {
    constexpr unsigned gap=8192,bank=primary+gap,next=bank+primary,trailer=next+512;
    auto b=directoryFixture(gap,true,1,true);
    fullWindow(b,0x90000);
    const auto pin=fixturePin(b,0x90000,true);
    Layout l{};
    assert(reviewBank({b.data(),b.size()},pin,l)==Result::layoutOnly);
    const auto preosTable=l.preos.data.offset+l.preos.args;
    for (size_t length:{0u,1u,0x80000u,0x8ffffu,0x90001u}) {
        assert(reviewBank({b.data(),length},pin,l)==Result::wrongDevice);
        assert(!l.devinit.boot.bytes);
    }
    unsigned refused=0;
    auto invalid=[&](Buffer &bad) {
        checksum(bad,0,primary);
        // Pin the changed fixture to exercise the grammar independently.
        auto p=fixturePin(bad,0x90000,true);
        assert(reviewBank({bad.data(),bad.size()},p,l)!=Result::layoutOnly);
        assert(!l.primary.bytes && !l.devinit.boot.bytes);
        ++refused;
    };
    for (unsigned off : {pcir,pcir+6,pcir+15,pcir+20,version,version+4,
                         primary+4,primary+10,primary+pcir+6,primary+npde,
                         primary+npde+10,bank+pcir,bank+pcir+4,bank+pcir+13,
                         next+pcir+6,next+pcir+14,next+pcir+21,trailer+pcir+6,
                         trailer+pcir+15,trailer+pcir+20,trailer+pcir+21}) {
        auto bad=b;
        bad.at(off)^=1;
        invalid(bad);
    }
    auto other=b;
    token(other,0,0,'i',2,25,version);
    word(other,version+0x17,0x1c20);
    checksum(other,0,primary);
    assert(reviewBank({other.data(),other.size()},fixturePin(other,0x90000,true),l)==Result::layoutOnly);
    word(other,version+0x17,0x1c21);
    invalid(other);
    other=b;
    dword(other,next+pcir+4,0x1c2010de);
    invalid(other);
    other=b;
    image(other,0x80000,0,8,true,false);
    invalid(other);
    other=b;
    std::memcpy(other.data()+0x80000,b.data()+bit,6);
    invalid(other);
    other=b;
    word(other,0x8fe00,0xaa55);
    word(other,0x8fe00+24,512);
    invalid(other);
    other=b;
    std::memcpy(other.data()+primary+directory,b.data()+bank+directory,18);
    invalid(other);
    other=b;
    dword(other,preosTable,0x01080401);
    dword(other,preosTable+4,1);
    invalid(other);
    std::printf("Bank review: %u invalid structures, five aperture lengths refused.\n",refused);
}

#ifdef ORCHARD_DMEM_WORDS
static void checkSurfaceBanks() {
    unsigned tested=0,refused=0;
    for (unsigned gap:{primary,primary*2,primary*3}) for (bool both:{false,true})
    for (unsigned count=1;count<=5;++count) for (unsigned n:{0u,1u,15u,31u,60u}) {
        auto b=directoryFixture(gap,both,n,count>1);
        const unsigned bank=primary+gap;
        if (count>2) {
            Buffer extra(b.end()-1024,b.end()-512);
            for (unsigned i=2;i<count;++i) b.insert(b.end()-512,extra.begin(),extra.end());
        }
        token(b,0,0,'i',2,25,version);
        word(b,version+23,0);
        word(b,init+22,62);
        word(b,init+26,73);
        const auto mem=bank+app+48+512+4*(n+n%7);
        word(b,mem+60,73);
        if (n==60) dword(b,mem+48,88*256);
        checksum(b,0,primary);

        uint32_t nv[25]{},ref[34]{};
        nvgpu_directory(b.data(),unsigned(b.size()),nv);
        vbios_reference(b.data(),unsigned(b.size()),ref);
        assert(nv[20]==gap && ref[1]==bank && ref[3]==3+count && ref[11]==bank+directory);
        assert(!std::memcmp(nv+21,ref+7,4*sizeof(uint32_t)) && nv[22]==62 && nv[24]==73);
        for (unsigned i:{0u,1u}) {
            const auto *a=nv+9*i,*p=ref+14+10*i;
            assert(!std::memcmp(a,p,7*sizeof(uint32_t)) && a[7]==p[8] && a[8]==p[9]);
        }
        const unsigned span=n%2 ? 0x80000 : 0x90000;
        fullWindow(b,span);
        auto pin=fixturePin(b,span,false);
        pin.banks=uint16_t(count);
        SurfaceMinimum m{};
        Layout empty{};
        assert(reviewBank({b.data(),b.size()},pin,empty)==Result::ambiguous);
        assert(!empty.primary.bytes && !empty.devinit.boot.bytes);
        assert(compareSurfaceBank({b.data(),b.size()},pin,m));
        assert(m.conflicts==(tableTail|scriptTail|sourcePointers|tableSpan|dataTransfer|dataGap|
                             (n ? uint32_t(codeTransfer) : 0u)));
        auto instructions=[](const uint32_t *a) { return (a[7]+a[1]+a[3]+255)/256; };
        const unsigned first=instructions(nv),second=instructions(nv+9);
        assert(m.imem==(first>second ? first : second) && m.dmem==(nv[19]+nv[24]+255)/256);
        assert(m.preos==unsigned(both) && (n!=60 || (m.imem==63 && m.dmem==89)));
        ++tested;
        auto no=[&](const Buffer &bad,const BankReference &other) {
            m={1,1,1,UINT32_MAX};
            assert(!compareSurfaceBank({bad.data(),bad.size()},other,m));
            assert(!m.imem && !m.dmem && !m.preos && !m.conflicts);
            ++refused;
        };
        auto mismatch=pin;
        mismatch.banks=count==1 ? 2 : 1;
        no(b,mismatch);
        b.back()^=1;
        no(b,pin);
        b.back()^=1;
        if (span!=b.size()) continue;
        // Re-pin each deliberate structural conflict. These must fail on
        // the shape or address check, not because an old digest is stale.
        auto fail=[&](Buffer &bad) {
            checksum(bad,0,primary);
            auto changed=fixturePin(bad,span,false);
            changed.banks=pin.banks;
            no(bad,changed);
        };
        for (unsigned off:{version,version+4,version+23,init+22,bank+pcir+6,
                           bank+primary+(count-1)*512+pcir+6}) {
            auto bad=b;
            bad.at(off)^=1;
            fail(bad);
        }
        auto bad=b;
        token(bad,0,0,'i',2,24,version);
        fail(bad);
        bad=b;
        word(bad,version+23,0x1c20);
        fail(bad);
        bad=b;
        word(bad,init+26,74);
        word(bad,mem+60,74);
        fail(bad);
        bad=b;
        descriptor(bad,primary+app,n,true);
        fail(bad);
        bad=b;
        dword(bad,mem+48,65536-72);
        fail(bad);
        bad=b;
        std::memcpy(bad.data()+0x80000,bad.data()+bit,6);
        fail(bad);
    }
    std::printf("Surface structures: %u dual-reader comparisons, %u refusals. No layouts returned.\n",
                tested,refused);

    // Isolate boot status, alignment and reversed placement without
    // exposing any untrusted offsets to either upstream reference.
    auto b=directoryFixture(primary,false,0,false);
    constexpr unsigned desc=primary*2+app,mem=desc+48+512;
    token(b,0,0,'i',2,25,version);
    word(b,version+23,0);
    word(b,init+22,62);
    word(b,init+26,73);
    word(b,512+62,0);
    for (unsigned i=73;i<76;++i) b.at(640+i)=0;
    dword(b,mem+40,128); dword(b,mem+44,512);
    dword(b,mem+48,192); dword(b,mem+52,640);
    word(b,mem+60,73);
    checksum(b,0,primary);
    fullWindow(b,0x90000);
    auto expect=[](const Buffer &image,uint32_t faults) {
        const auto pin=fixturePin(image,0x90000,false);
        SurfaceMinimum m{};
        assert(compareSurfaceBank({image.data(),image.size()},pin,m));
        assert(m.conflicts==faults);
    };
    expect(b,0);
    for (unsigned slot:{0u,1u}) {
        auto reverse=b;
        reverse.at(mem+7)=2;
        dword(reverse,mem+8+8*(1-slot),1);
        dword(reverse,mem+12+8*(1-slot),32);
        dword(reverse,mem+8+8*slot,3);
        dword(reverse,mem+12+8*slot,96);
        dword(reverse,mem+104,0);
        expect(reverse,0);
        dword(reverse,mem+104,1);
        expect(reverse,bootStatus);
        dword(reverse,mem+104,0);
        for (unsigned offset:{120u,124u}) {
            dword(reverse,mem+12+8*slot,offset);
            expect(reverse,bootStatus);
        }
        if (!slot) continue;
        for (unsigned offset:{4u,24u,40u,95u,128u,UINT32_MAX}) {
            dword(reverse,mem+20,offset);
            expect(reverse,bootStatus);
        }
        reverse.at(mem+7)=3;
        dword(reverse,mem+20,96); dword(reverse,mem+24,3); dword(reverse,mem+28,96);
        expect(reverse,bootStatus);
    }
    auto bad=b;
    dword(bad,desc+44,127);
    expect(bad,dataOrigin);
    dword(bad,desc+44,124);
    expect(bad,dataGap);
    bad=b;
    dword(bad,mem+40,208); dword(bad,mem+48,128);
    expect(bad,tableSpan|dataTransfer);
    std::puts("Surface packing boundaries: 19 status, alignment and ordering cases.");
}
#endif

static void checkDirectory() {
    checkBiosData();
    checkBankBoundaries();
#ifdef ORCHARD_DMEM_WORDS
    checkSurfaceBanks();
#endif
    unsigned tested=0;
    for (unsigned gap:{primary,primary*2,primary*3}) for (bool both:{false,true})
    for (bool repeat:{false,true}) for (unsigned n=0;n<32;++n) {
        auto b=directoryFixture(gap,both,n,repeat);
        const unsigned bank=primary+gap;
        uint32_t nv[25]{},ref[34]{},direct[20]{};
        nvgpu_directory(b.data(),unsigned(b.size()),nv);
        vbios_reference(b.data(),unsigned(b.size()),ref);
        nvgpu_reference(b.data(),bank+app,both ? bank+preos : 0,direct);
        assert(!std::memcmp(nv,direct,sizeof(direct)));
        assert(nv[20]==gap && ref[0]==primary && ref[1]==bank &&
               ref[2]==primary && ref[3]==4u+repeat && ref[11]==bank+directory);
        assert(!std::memcmp(&nv[21],&ref[7],4*sizeof(uint32_t)));
        for (unsigned i:{0u,1u}) {
            const auto *a=nv+9*i,*p=ref+14+10*i;
            assert(!std::memcmp(a,p,7*sizeof(uint32_t)) && a[7]==p[8] && a[8]==p[9]);
        }
        Layout empty{};
        assert(inspect({b.data(),b.size()},empty)==Result::wrongDevice);
        assert(!empty.devinit.boot.bytes);
        const unsigned span=n&1 ? 0x80000 : 0x90000;
        const size_t initial=b.size();
        fullWindow(b,span);
        const auto pin=fixturePin(b,span,repeat);
        Layout l{};
        const auto review=[&](const Buffer &image,const BankReference &reference) {
            return reviewBank({image.data(),image.size()},reference,l);
        };
        assert(review(b,pin)==Result::layoutOnly);
        assert(l.tables.offset==nv[21] && l.scripts.offset==nv[23] &&
               l.devinit.boot.offset==nv[0] && l.preos.boot.offset==nv[9] &&
               l.tableBase==nv[18] && l.scriptBase==nv[19] &&
               l.extension.offset==bank && l.images==ref[3]);
        assert(review(b,{})==Result::wrongDevice && !l.devinit.boot.bytes);
        auto swapped=pin;
        ++swapped.extension;
        assert(review(b,swapped)==Result::wrongDevice);
        swapped=pin;
        swapped.digest[n]^=1;
        assert(review(b,swapped)==Result::wrongDevice);
        b.back()^=1;
        assert(review(b,pin)==Result::wrongDevice);
        b.back()^=1;
        b.resize(initial);
        auto conflict=[&](Buffer &other) {
            fullWindow(other,span);
            assert(review(other,pin)==Result::wrongDevice);
            assert(review(other,fixturePin(other,span,repeat))==Result::ambiguous);
            assert(!l.devinit.boot.bytes && !l.primary.bytes);
        };

        // Logical table address, conflicting first-try descriptor and
        // mismatched public/private EFI lengths are independent conflicts.
        auto logical=b;
        word(logical,init+20,primary+512);
        checksum(logical,0,primary);
        nvgpu_directory(logical.data(),unsigned(logical.size()),nv);
        vbios_reference(logical.data(),unsigned(logical.size()),ref);
        assert(nv[21]==primary+512 && ref[7]==bank+512);
        conflict(logical);
        auto shadow=b;
        descriptor(shadow,primary+app,n+1,true);
        nvgpu_directory(shadow.data(),unsigned(shadow.size()),nv);
        assert(nv[0]==primary+app+48 && nv[0]!=ref[14]);
        conflict(shadow);
        auto shortened=b;
        word(shortened,primary+pcir+16,(gap-512)/512);
        std::memset(nv,0,sizeof(nv));
        nvgpu_directory(shortened.data(),unsigned(shortened.size()),nv);
        assert(nv[20]==gap-512 && !nv[0]);
        conflict(shortened);
        ++tested;
    }
    std::printf("PCI to BIT: %u GP106 directory agreements, %u address conflicts. No approval.\n",
                tested,3*tested);
}
#endif
