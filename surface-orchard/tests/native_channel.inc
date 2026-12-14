// SPDX-License-Identifier: GPL-2.0-only
// Compare NXP's two metadata routes against the host's channel plan.
extern "C" int metadataChannel(unsigned,int);

static void channelChecks() {
    unsigned valid=0;
    for (unsigned ch=0;ch<=255;++ch) for (unsigned five=0;five<=1;++five) {
        const bool allowed=orchard::wifi::supportedBand(ch) && five==(ch>14);
        checkHost(metadataChannel(ch,five)==allowed);
        valid+=allowed;
    }
    checkHost(valid==39);
    uint8_t body[72]={0,0,0,0,0,0,0,0,100,0,1,0,0,sizeof(ssid),'S','B','2',61,22,36};
    orchard::wifi::Beacon b{};
    auto decode=[&](size_t n){return orchard::wifi::parse(b,bssid,ssid,sizeof(ssid),36,-45,body,n);};
    for (unsigned ch=0;ch<=255;++ch) {
        body[19]=ch;
        checkHost(decode(41)==(ch==36));
    }
    body[19]=36;
    memcpy(body+41,body+17,24);
    checkHost(!decode(65));
    for (unsigned n=0;n<=24;++n) {
        body[18]=n;
        checkHost(decode(19+n)==(n==22));
    }
    body[18]=22;
    body[41]=3; body[42]=1; body[43]=36;
    checkHost(decode(44));
    memcpy(body+44,body+41,3);
    checkHost(!decode(47));
    body[43]=40;
    checkHost(!decode(44));
    puts("Channel: 39 valid metadata combinations, 473 denied. HT/DS agreement and lengths checked.");
}
