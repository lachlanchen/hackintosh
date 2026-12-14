// SPDX-License-Identifier: GPL-2.0-only
// A single WPA2-CCMP beacon with an extra WPA-CCMP IE in either order.
static void testPersonal() {
    constexpr uint8_t wpa[]={221,22, 0,80,242,1, 1,0, 0,80,242,4,
                              1,0, 0,80,242,4, 1,0, 0,80,242,2};
    using S=StationStep;
    unsigned accepted=0, denied=0;
    for (unsigned mode=0;mode<4;++mode) {
        uint8_t frame[100]{};
        memcpy(frame,body,21);
        frame[10]=0x11;
        const unsigned legacy=sizeof(wpa)+(mode&2);
        const unsigned at=(mode&1)?21:43,rsnAt=(mode&1)?21+legacy:21;
        const unsigned len=43+legacy;
        memcpy(frame+at,wpa,sizeof(wpa));
        frame[at+1]=legacy-2;
        memcpy(frame+rsnAt,body+21,22);
        Beacon b{};
        assert(parse(b,addr,name,sizeof(name),36,-50,frame,len));
        assert(b.security()==Security::wpa2);
        AirportWCL::JoinRequest j{};
        j.lowerAuth=1; j.keyLength=32; j.ssidLength=sizeof(name);
        memcpy(j.ssid,name,sizeof(name));
        memcpy(j.bssid,addr,sizeof(addr));
        memcpy(j.rsn,body+21,22);
        for (unsigned mask=0;mask<65536;++mask) {
            j.upperAuth=mask;
            j.keyCipher=6+(mode&1);
            j.rsnLength=(mode&2)?22:0;
            bool ok=b.selected(j);
            assert(ok==(mask==8 || mask==10));
            ok ? ++accepted : ++denied;
        }
        j.upperAuth=10;
        auto deny=[&](S s){ assert(b.decision(j)==s && !b.selected(j)); ++denied; };
        j.keyLength=0; deny(S::material); j.keyLength=32;
        j.keyCipher=1; deny(S::material); j.keyCipher=6;
        j.lowerAuth=0; deny(S::authentication); j.lowerAuth=1;
        j.ssid[1]^=1; deny(S::candidate); j.ssid[1]^=1;
        j.channelSpec=0xd028; deny(S::specification); j.channelSpec=0xd024;
        j.rsnLength=22; j.rsn[20]=0x40; deny(S::overrideIE);
        j.rsn[20]=0; j.rsnLength=258; deny(S::overrideIE);
        j.rsnLength=sizeof(wpa); memcpy(j.rsn,wpa,sizeof(wpa));
        deny(S::overrideIE);
        j.rsnLength=0;
        assert(b.selected(j));

        // An advertised suite, version or count must not be ambiguous.
        for (unsigned i=6;i<sizeof(wpa);++i) {
            b.elements[at-12+i]^=1;
            deny(S::advertisement);
            b.elements[at-12+i]^=1;
        }
        for (unsigned i=2;i<20;++i) {
            b.elements[rsnAt-12+i]^=1;
            deny(S::advertisement);
            b.elements[rsnAt-12+i]^=1;
        }
        b.elements[rsnAt-12+20]|=0x40;
        deny(S::advertisement);
        b.elements[rsnAt-12+20]=0;
        b.meta.capability=1;
        deny(S::advertisement);
        b.meta.capability=0x11;
        const auto initial=b.meta.ieLength;
        for (unsigned i=0;i<2;++i) {
            const unsigned k=i?22:sizeof(wpa);
            memcpy(b.elements+initial,i?body+21:wpa,k);
            for (unsigned n=1;n<=k;++n) {
                b.meta.ieLength=initial+n;
                deny(S::advertisement);
            }
        }
        b.meta.ieLength=MaxIE+1;
        deny(S::advertisement);
        assert(!parse(b,addr,name,sizeof(name),36,-50,frame,len-1));
        memcpy(frame+21,wpa,sizeof(wpa));
        assert(parse(b,addr,name,sizeof(name),36,-50,frame,21+sizeof(wpa)));
        deny(S::advertisement);
        j.upperAuth=0; j.keyLength=0;
        deny(S::advertisement);
    }
    printf("Mixed security: %u authorized WPA2 choices; %u rejected cases. No legacy fallback.\n",
           accepted,denied);
}
