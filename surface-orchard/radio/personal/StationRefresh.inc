// SPDX-License-Identifier: GPL-2.0-only
// The host already required a directed match before touching the key.
// For a history hint also replace the incomplete Apple BSS with that
// fresh beacon, after a positive join and before publishing anything.
bool OrchardInfra::refresh() {
    const auto &old=target.meta;
    const auto mode=old.capability&0x10 ? orchard::wifi::Security::wpa2 : orchard::wifi::Security::open;
    unsigned count=0,index=0;
    for (unsigned i=0;;++i) {
        unsigned available=0;
        if (!readBeacon(i,available) || available>orchard::wifi::MaxSites ||
            (i && available!=count)) return false;
        count=available;
        if (i>=count) break;
        if (memcmp(scratch.meta.bssid,old.bssid,6)) continue;
        if (index) return false;
        index=i+1;
    }
    unsigned available=0;
    if (!index || !readBeacon(index-1,available) || available!=count ||
        !old.ssidLength || old.ssidLength>32 || old.ssidLength!=scratch.meta.ssidLength ||
        memcmp(scratch.meta.bssid,old.bssid,6) || memcmp(scratch.meta.ssid,old.ssid,old.ssidLength) ||
        !plan.allowed(old.channel) || scratch.meta.channel!=old.channel ||
        scratch.meta.channelSpec!=old.channelSpec || scratch.security()!=mode) return false;
    scratch.meta.rssi=old.rssi;
    target=scratch;
    return true;
}
