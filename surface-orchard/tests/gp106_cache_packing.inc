// SPDX-License-Identifier: MIT
// Only generated ROMs. No command, PCI address or saved cache is consumed.
static void testCachePacking() {
    using Check=CacheGeometry::Check;
    constexpr unsigned bios=400, mem=2*primary+app+48+512;
    unsigned cases=0;
    for (unsigned span:{0x80000u,0x90000u}) for (bool repeated:{false,true}) {
        auto good=directoryFixture(primary,true,0,repeated);
        good.resize(span,0xff);
        token(good,0,0,'i',2,25,version);
        word(good,version+23,0);
        word(good,init+22,62);
        word(good,init+26,73);
        word(good,mem+60,73);
        dword(good,mem+40,128);
        dword(good,mem+44,512);
        dword(good,mem+48,192);
        dword(good,mem+52,640);
        good[574]=good[575]=0;
        good[713]=good[714]=good[715]=0;
        auto check=[&](Buffer &b,Check status,bool second,unsigned flags) {
            checksum(b,bit,12);
            checksum(b,0,primary);
            const orchard::firmware::Bytes input{b.data(),b.size()};
            CacheGeometry info{};
            assert(surfaceCacheRecord(input,&info));
            assert(info.banks==1+unsigned(repeated) && info.init && info.combined);
            assert(info.check==status && info.biosData==second && info.conflicts==flags);
            Layout out{};
            assert(inspect(input,out)==Result::wrongDevice && !out.images);
            ++cases;
        };
        check(good,Check::measured,false,0);
        good[bit+10]=4;
        token(good,0,3,'B',1,22,bios);
        std::memcpy(good.data()+bios,good.data()+version,5);
        check(good,Check::measured,true,0);
        for (unsigned fault=0;fault<10;++fault) {
            auto b=good;
            switch (fault) {
            case 0: ++b[bios+4]; check(b,Check::biosConflict,false,0); break;
            case 1: token(b,0,3,'B',1,22,version); check(b,Check::biosConflict,false,0); break;
            case 2: dword(b,primary+app,0); check(b,Check::pointers,true,0); break;
            case 3: ++b[574]; check(b,Check::measured,true,tableTail); break;
            case 4: ++b[715]; check(b,Check::measured,true,scriptTail); break;
            case 5: ++b[mem+44]; check(b,Check::measured,true,sourcePointers); break;
            case 6: dword(b,mem+48,196); check(b,Check::measured,true,tableSpan); break;
            case 7: dword(b,mem+40,132); dword(b,mem+48,196);
                    check(b,Check::measured,true,dataGap); break;
            case 8: dword(b,mem+40,384); dword(b,mem+48,448);
                    check(b,Check::measured,true,dataGap|dataTransfer); break;
            case 9: ++b[575]; ++b[713]; ++b[mem+52];
                    check(b,Check::measured,true,tableTail|scriptTail|sourcePointers); break;
            }
        }
        CacheGeometry stale{};
        assert(surfaceCacheRecord({good.data(),good.size()},&stale) && stale.check==Check::measured);
        assert(surfaceCacheRecord({good.data(),span-512},&stale));
        assert(stale.check==Check::unavailable && !stale.conflicts && !stale.biosData);
        assert(!surfaceCacheRecord({nullptr,span},&stale) && stale.check==Check::unavailable);
    }
    std::printf("DEVINIT cache comparison: %u generated cases, no firmware approval.\n",cases);
}
