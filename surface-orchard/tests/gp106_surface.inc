// SPDX-License-Identifier: MIT
// Generated data, no runtime pin selection. Always recalculate the test
// digest, even when changing an otherwise unused byte in a header.
static void checkSurfaceStructure(const Buffer &source) {
    constexpr unsigned bank=primary+8192, next=bank+40960, bios=400;
    constexpr unsigned base=bank+app, mem=base+48+imemEnd-4;
    unsigned accepted=0,refused=0;
    for (unsigned span:{0x80000u,0x90000u}) {
        auto check=[&](Buffer &image,bool want) {
            checksum(image,bit,12);
            checksum(image,0,primary);
            if (span<image.size()) std::memcpy(image.data()+span,image.data(),image.size()-span);
            const auto pin=fixturePin(image,span,true);
            assert(surfaceFixtureAgrees({image.data(),image.size()},pin)==want);
            if (want) ++accepted;
            else ++refused;
        };
        auto image=source;
        check(image,true);
        // PRE_OS's last data word can differ even when 63/89 is unchanged.
        // Its descriptor stores 128 data bytes, not all necessarily loaded.
        constexpr unsigned data=preos+48+512+4*(17+17%7);
        for (unsigned n=125;n<128;++n) {
            auto b=source;
            dword(b,preos+44,n);
            for (unsigned i=n;i<128;++i) b.at(data+i)=0;
            check(b,true);
            for (unsigned i=n;i<128;++i) {
                b.at(data+i)=1;
                check(b,false);
                b.at(data+i)=0;
            }
        }
        // Zero outside the stored application is not its own padding.
        auto shortApp=source;
        dword(shortApp,preos+44,126);
        dword(shortApp,preos,data-preos-48+126);
        dword(shortApp,preos+4,data-preos-48+126);
        shortApp.at(data+126)=shortApp.at(data+127)=0;
        check(shortApp,false);
        // The short reference must still account for every physical byte.
        const auto current=fixturePin(image,span,true);
        image.back()^=1;
        assert(!surfaceFixtureAgrees({image.data(),image.size()},current));
        for (unsigned off:{pcir+4,pcir+6,primary+pcir+6,bank+pcir+6,next+pcir+6,next+512+pcir+6,
                           version,version+4,version+23,version+24,bios,bios+4,bit+30,
                           init+22,512u+62,512u+63,640u+73,640u+74,640u+75,mem+44,mem+52}) {
            auto b=source;
            b.at(off)^=1;
            check(b,false);
        }
        for (unsigned n:{0u,4u,5u,23u,24u}) {
            auto b=source;
            token(b,0,0,'i',2,n,version);
            check(b,false);
        }
        for (unsigned product:{1u,0x1c00u,0x1c20u,0xffffu}) {
            auto b=source;
            word(b,version+23,product);
            check(b,false);
        }
        image=source;
        image.at(bit+10)=3; // matching i version, but no B
        check(image,false);
        image=source;
        word(image,init+26,74);
        word(image,mem+60,74);
        check(image,false);
        image=source;
        dword(image,base+8,260);
        dword(image,base+16,256);
        check(image,false);
        image=source;
        dword(image,base+44,dmemEnd-144); // 4-byte hole, same upper bound
        check(image,false);
        image=source;
        dword(image,mem+48,dmemEnd-72); // 4-byte gap between table and script
        check(image,false);
        image=source;
        image.at(mem+7)=2;
        dword(image,mem+16,3);
        dword(image,mem+20,96);
        dword(image,mem+104,0);
        check(image,true);
        dword(image,mem+104,1); // disagreement with the staged status clear
        check(image,false);
    }
    std::printf("Surface service structures: %u accepted, %u re-pinned conflicts refused. Generated only.\n",
                accepted,refused);
}
