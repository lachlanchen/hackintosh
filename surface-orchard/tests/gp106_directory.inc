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

static void checkDirectory() {
    checkBankBoundaries();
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
