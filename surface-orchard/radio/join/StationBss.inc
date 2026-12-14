// SPDX-License-Identifier: GPL-2.0-only
// WCLNetManager copies 188 bytes of legacy rates, 16 HT, 8 VHT and 8 HE,
// followed by an MLO bit and the bounded 257-byte RSN information element.
// These are the selected BSS's advertised capabilities, not measured speed.
static bool extendedBss(const orchard::wifi::Beacon &b,void *out) {
    if (!out || b.meta.ieLength>sizeof(b.elements)) return false;
    auto bytes=static_cast<uint8_t *>(out);
    bzero(bytes,480);
    auto put=[bytes](size_t off,uint32_t value) { memcpy(bytes+off,&value,sizeof(value)); };
    put(0,APPLE80211_VERSION);
    put(188,APPLE80211_VERSION);
    put(204,APPLE80211_VERSION);
    put(212,APPLE80211_VERSION);
    bytes[208]=bytes[209]=bytes[216]=bytes[217]=0xff;
    unsigned count=0;
    bool ht=false,vht=false,rsn=false;
    for (size_t i=0;i<b.meta.ieLength;) {
        if (b.meta.ieLength-i<2) return false;
        const unsigned type=b.elements[i], n=b.elements[i+1];
        i+=2;
        if (n>b.meta.ieLength-i) return false;
        const auto data=b.elements+i;
        switch (type) {
        case 1: // Supported Rates
        case 50: // Extended Supported Rates
            for (unsigned j=0;j<n && count<15;++j) {
                const uint8_t rate=data[j]&0x7f;
                // BSS membership selectors do not describe a PHY rate.
                if (!rate || rate>108) continue;
                unsigned slot=0;
                while (slot<count && bytes[12+12*slot]!=rate) ++slot;
                if (slot==count) {
                    ++count;
                    put(8+12*slot,APPLE80211_VERSION);
                    put(12+12*slot,rate);
                }
                if (data[j]&0x80) put(16+12*slot,1);
            }
            break;
        case 45: // HT Capabilities: RX MCS indices 0..76
            if (n==26 && !ht) {
                memcpy(bytes+192,data+3,10);
                bytes[201]&=0x1f;
                ht=true;
            }
            break;
        case 191: // VHT Capabilities: AP transmit MCS/NSS map
            if (n==12 && !vht) {
                memcpy(bytes+208,data+8,2);
                vht=true;
            }
            break;
        case 48:
            if (rsn || !orchard::wifi::ccmpPersonal(data,n)) return false;
            memcpy(bytes+221,data-2,n+2);
            rsn=true;
            break;
        default: break;
        }
        i+=n;
    }
    bytes[4]=static_cast<uint8_t>(count);
    return b.security()==(rsn ? orchard::wifi::Security::wpa2 : orchard::wifi::Security::open);
}

IOReturn OrchardInfra::updateLink(const void *p) {
    if (!p) return kIOReturnBadArgument;
    const auto data=static_cast<const uint8_t *>(p);
    if (data[6]>1 || data[7]>1 || data[8]>1) return kIOReturnBadArgument;
    if (!data[6]) {
        const auto debounce=AirportWCL::read32(data+12);
        setCurrentApAddress(nullptr);
        return setLinkStateInternal(kIO80211NetworkLinkDown,0,debounce!=0,debounce);
    }
    if ((!up && !publishing) || memcmp(data,target.meta.bssid,6)) return kIOReturnNotReady;
    ether_addr ap{};
    memcpy(&ap,data,sizeof(ap));
    if (data[8]) setCurrentApAddress(&ap);
    if (!data[7]) return kIOReturnSuccess;
    return setLinkStateInternal(kIO80211NetworkLinkUp,0,false,0);
}
