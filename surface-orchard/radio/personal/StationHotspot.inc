// SPDX-License-Identifier: GPL-2.0-only
// AP advertisements only. The client's RSN override is still checked with
// ccmpPersonal, and the firmware must still send its single WPA2-PSK IE.
// Keep one inspectable parsing boundary in the private peer build.
__attribute__((noinline)) inline bool transitionPersonal(const uint8_t *rsn, size_t n) {
    static const uint8_t prefix[]={1,0, 0,15,172,4, 1,0, 0,15,172,4, 2,0};
    static const uint8_t psk[]={0,15,172,2}, sae[]={0,15,172,8};
    static const uint8_t bip[]={0,15,172,6};
    if (!rsn || (n!=24 && n!=26 && n!=30) || memcmp(rsn,prefix,sizeof(prefix))) return false;
    const auto a=rsn+sizeof(prefix), b=a+sizeof(psk);
    if (!((!memcmp(a,psk,4) && !memcmp(b,sae,4)) ||
          (!memcmp(a,sae,4) && !memcmp(b,psk,4)))) return false;
    // PMF capable, never required. No PMKID list or unknown management cipher.
    if ((rsn[22]&0xc0)!=0x80 || (n>=26 && AirportWCL::read16(rsn+24))) return false;
    return n!=30 || !memcmp(rsn+26,bip,sizeof(bip));
}
