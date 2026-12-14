// SPDX-License-Identifier: GPL-2.0-only
// Included in orchard::wifi after ccmpPersonal(). Keep the first 20 step
// numbers stable. Export only a decision, never the contents of a join.
enum class StationStep : uint32_t {
    none, latency, address, readback, identity, decode, stale, lookup,
    duplicate, channel, filter, policy, missing, submit, pending, associated, rejected,
    extended, linkUpdate, qos, candidate, specification, advertisement, authentication,
    material, overrideIE
};

inline bool companionWpa(const uint8_t *ie,unsigned n) {
    // A second, legacy advertisement, NOT an acceptable association IE.
    // Restrict it to the observed WPA v1 CCMP/PSK form, with or without
    // its two capability bytes. Never negotiate it or accept TKIP.
    static const uint8_t companion[]={
        0,80,242,1, 1,0, 0,80,242,4, 1,0, 0,80,242,4, 1,0, 0,80,242,2
    };
    return ie && (n==sizeof(companion) || n==sizeof(companion)+2) &&
           !memcmp(ie,companion,sizeof(companion));
}

inline Security advertised(const BeaconMetadata &meta,const uint8_t (&ies)[MaxIE]) {
    if (meta.ieLength>sizeof(ies)) return Security::unknown;
    bool legacy=false,rsn=false;
    for (size_t i=0;i<meta.ieLength;) {
        if (meta.ieLength-i<2) return Security::unknown;
        const unsigned type=ies[i], n=ies[i+1];
        i+=2;
        if (n>meta.ieLength-i) return Security::unknown;
        if (type==48) {
            if (rsn || !ccmpPersonal(ies+i,n)) return Security::unknown;
            rsn=true;
        } else if (type==221 && n>=4 && !memcmp(ies+i,"\x00\x50\xf2\x01",4)) {
            if (legacy || !companionWpa(ies+i,n)) return Security::unknown;
            legacy=true;
        }
        i+=n;
    }
    if (!(meta.capability&0x10)) return !legacy && !rsn ? Security::open : Security::unknown;
    return rsn ? Security::wpa2 : Security::unknown;
}

inline StationStep selection(const BeaconMetadata &meta,const uint8_t (&ies)[MaxIE],
                             const AirportWCL::JoinRequest &request) {
    using Auth=AirportWCL::LegacyAuth;
    using Step=StationStep;
    if (!meta.ssidLength || meta.ssidLength>32 || request.ssidLength!=meta.ssidLength ||
        !address(request.bssid) || memcmp(request.bssid,meta.bssid,6) ||
        memcmp(request.ssid,meta.ssid,meta.ssidLength)) return Step::candidate;
    if (request.channelSpec && request.channelSpec!=meta.channelSpec) return Step::specification;
    const auto security=advertised(meta,ies);
    if (security==Security::unknown) return Step::advertisement;
    if (!AirportWCL::validRSNOverride(request.rsn,request.rsnLength)) return Step::overrideIE;
    const auto auth=AirportWCL::classifyLegacyAuth(request);
    if (security==Security::open)
        return auth==Auth::Open && !request.rsnLength ? Step::none : Step::authentication;

    // Apple uses an allowed-protocol bitmask. Accept WPA2-PSK alone or
    // alongside WPA-PSK; the host still sends exactly one RSN-CCMP IE.
    constexpr uint32_t wpa=1U<<1,wpa2=1U<<3;
    if (request.lowerAuth!=1 || (request.upperAuth!=wpa2 && request.upperAuth!=(wpa2|wpa)))
        return Step::authentication;
    if (auth!=Auth::Personal) return Step::material;
    if (request.rsnLength && (request.rsn[0]!=48 ||
        !ccmpPersonal(request.rsn+2,request.rsnLength-2))) return Step::overrideIE;
    return Step::none;
}
