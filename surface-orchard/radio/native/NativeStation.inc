// SPDX-License-Identifier: GPL-2.0-only
// Runs on the controller's serial Wi-Fi work queue. Firmware completion
// callbacks never call WCL while holding a firmware or MLAN lock.
#include <mach/mach_time.h>

static uint64_t afterMS(uint32_t ms) {
    uint64_t deadline=0;
    clock_interval_to_deadline(ms,kMillisecondScale,&deadline);
    return deadline;
}

static uint64_t continuousMS() {
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_continuous_time(),&ns);
    return ns/1000000;
}

bool OrchardInfra::configure(MarvellW8897Controller *owner) {
    if (!owner || !IO80211InfraInterface::init()) return false;
    IOEthernetAddress hw{};
    ether_addr address{};
    static_assert(sizeof(hw)==sizeof(mac) && sizeof(address)==sizeof(mac));
    if (owner->getHardwareAddress(&hw)!=kIOReturnSuccess) return false;
    memcpy(mac,&hw,sizeof(mac));
    memcpy(&address,mac,sizeof(mac));
    plan=owner->countryPlan;
    if (!IO80211SkywalkInterface::init(owner,&address)) return false;
    queue=owner->getWorkQueue();
    if (!queue) return false;
    queue->retain();
    timer=IOTimerEventSource::timerEventSource(this,tick);
    if (!timer || queue->addEventSource(timer)!=kIOReturnSuccess) return false;
    attached=true;
    card=owner;
    stopped=false;
    return true;
}

void OrchardInfra::shutdown() {
    if (queue && attached) {
        call(Request::shutdown);
        queue->removeEventSource(timer);
        attached=false;
    }
}

void OrchardInfra::free() {
    shutdown();
    OSSafeReleaseNULL(timer);
    OSSafeReleaseNULL(queue);
    IO80211InfraProtocol::free();
}

IOReturn OrchardInfra::call(Request request,void *data) {
    if (!queue) return kIOReturnNotReady;
    if (queue->inGate()) return handle(request,data);
    return queue->runAction([](OSObject *object,void *cmd,void *p,void *,void *) -> IOReturn {
        return static_cast<OrchardInfra *>(object)->handle(*static_cast<Request *>(cmd),p);
    },this,&request,data,nullptr,nullptr);
}

bool OrchardInfra::notify(unsigned code,void *p,unsigned size) {
    if (!stopped && card) {
        const bool nested=announcing;
        announcing=true;
        const auto rc=card->postMessage(this,code,p,size,true);
        announcing=nested;
        if (rc) {
            noticeFailed=true;
            if (card) card->setProperty("OrchardNoticeError",static_cast<uint32_t>(rc),32);
        }
        return !rc;
    }
    return false;
}

IOReturn OrchardInfra::getHW_ADDR(apple80211_hw_mac_address *out) {
    if (!out) return kIOReturnBadArgument;
    AirportWCL::HardwareAddress value{};
    if (!AirportWCL::copyHardwareAddress(mac,value)) return kIOReturnNotReady;
    memcpy(out,&value,sizeof(value));
    return kIOReturnSuccess;
}

IOReturn OrchardInfra::setMacAddress(ether_addr &requested) {
    auto update=AirportWCL::planMacUpdate(mac,reinterpret_cast<const uint8_t *>(&requested),6,false);
    if (update==AirportWCL::MacUpdate::Invalid) return kIOReturnBadArgument;
    return update==AirportWCL::MacUpdate::Unchanged ? kIOReturnSuccess : kIOReturnUnsupported;
}

IOReturn OrchardInfra::getOP_MODE(apple80211_opmode_data *out) {
    if (!out) return kIOReturnBadArgument;
    *out={APPLE80211_VERSION,APPLE80211_M_STA};
    return kIOReturnSuccess;
}

static apple80211_channel channelInfo(const orchard::wifi::ChannelPlan &plan,unsigned ch) {
    uint32_t flags=APPLE80211_C_FLAG_20MHZ | (ch>14 ? APPLE80211_C_FLAG_5GHZ : APPLE80211_C_FLAG_2GHZ);
    if (plan.dfs(ch)) flags|=APPLE80211_C_FLAG_DFS;
    if (!plan.passive(ch)) flags|=APPLE80211_C_FLAG_ACTIVE;
    return {APPLE80211_VERSION,ch,flags};
}

IOReturn OrchardInfra::getSUPPORTED_CHANNELS(apple80211_sup_channel_data *out) {
    if (!out) return kIOReturnBadArgument;
    bzero(out,sizeof(*out));
    out->version=APPLE80211_VERSION;
    for (unsigned ch=1;ch<sizeof(plan.channels);++ch) {
        if (!plan.allowed(ch)) continue;
        if (out->num_channels>=APPLE80211_MAX_CHANNELS) return kIOReturnNoSpace;
        out->supported_channels[out->num_channels++]=channelInfo(plan,ch);
    }
    return out->num_channels ? kIOReturnSuccess : kIOReturnNotReady;
}

IOReturn OrchardInfra::getHW_SUPPORTED_CHANNELS(apple80211_sup_channel_data *out) {
    return getSUPPORTED_CHANNELS(out);
}

IOReturn OrchardInfra::getCHANNELS_INFO(apple80211_channels_info *p) {
    if (!p) return kIOReturnBadArgument;
    return plan.fill(*reinterpret_cast<AirportWCL::NativeChannelInfo *>(p)) ? kIOReturnSuccess : kIOReturnNotReady;
}

IOReturn OrchardInfra::getWCL_CHANNELS_INFO(apple80211ChannelInfo *p) {
    if (!p) return kIOReturnBadArgument;
    return plan.fill(*reinterpret_cast<AirportWCL::ChannelInfo *>(p)) ? kIOReturnSuccess : kIOReturnNotReady;
}

IOReturn OrchardInfra::getWCL_BSS_INFO(apple80211_beacon_msg *p) { return call(Request::bss,p); }
IOReturn OrchardInfra::getCHANNEL(apple80211_channel_data *p) { return call(Request::channel,p); }
IOReturn OrchardInfra::getRSSI(apple80211_rssi_data *p) { return call(Request::rssi,p); }
IOReturn OrchardInfra::setWCL_SCAN_REQ(apple80211ScanRequest *p) { return call(Request::scan,p); }
IOReturn OrchardInfra::setWCL_SCAN_ABORT(void *) { return call(Request::abort); }
IOReturn OrchardInfra::setWCL_ASSOCIATE(apple80211AssocCandidates *p) { return call(Request::join,p); }
IOReturn OrchardInfra::setWCL_JOIN_ABORT(void *) { return call(Request::cancel); }
IOReturn OrchardInfra::setWCL_LEAVE_NETWORK(apple80211_leave_network *) { return call(Request::leave); }
IOReturn OrchardInfra::setWCL_LINK_UP_DONE(void *) { return call(Request::linked); }

#include "NativeFlow.inc"
