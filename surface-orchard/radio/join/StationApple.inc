// SPDX-License-Identifier: GPL-2.0-only
IOReturn OrchardInfra::getWCL_LOW_LATENCY_INFO(apple80211_low_latency_info *out) {
    // WCLJoinManager requests exactly four bytes on 24G720. No low-latency
    // reservation exists on this single-station device.
    if (!out) return kIOReturnBadArgument;
    bzero(out,sizeof(uint32_t));
    return call(Request::latency);
}

IOReturn OrchardInfra::setMacAddress(ether_addr &requested) {
    static_assert(sizeof(requested)==sizeof(activeMac));
    return call(Request::address,&requested);
}

IOReturn OrchardInfra::getWCL_EXTENDED_BSS_INFO(apple80211_extended_bss_info *out) {
    static_assert(sizeof(apple80211_rate_set_data)==188 && sizeof(apple80211_mcs_index_set_data)==16);
    return call(Request::extended,out);
}

IOReturn OrchardInfra::setWCL_LINK_STATE_UPDATE(apple80211_wcl_update_link_state *in) {
    return call(Request::linkUpdate,in);
}

IOReturn OrchardInfra::setWCL_UPDATE_FAST_LANE(apple80211_fastlane *in) {
    return call(Request::qos,in);
}

bool OrchardInfra::addressReady() {
    // IO80211MacAddressAgent updates its own record after setMacAddress
    // returns. On a deferred BSD attachment the lladdr can still lag it.
    ether_addr agent{}, bsd{};
    auto fn=getBSDInterface();
    if (!fn || getHardwareAddress(&agent)!=kIOReturnSuccess ||
        memcmp(&agent,activeMac,sizeof(activeMac)) ||
        ifnet_lladdr_copy_bytes(fn,&bsd,sizeof(bsd))) return false;
    if (!memcmp(&bsd,activeMac,sizeof(activeMac))) return true;
    const bool nested=announcing;
    announcing=true;
    setLinkLayerAddress(&agent);
    announcing=nested;
    return !stopped && card && fn==getBSDInterface() &&
        !ifnet_lladdr_copy_bytes(fn,&bsd,sizeof(bsd)) && !memcmp(&bsd,activeMac,sizeof(activeMac));
}
