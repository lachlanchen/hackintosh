// SPDX-License-Identifier: GPL-2.0-only
// Use both versions the native controller can supply. Every GET must
// initialize its complete record and nothing outside it.
static void inactiveSetup(OrchardPeerInterface &p,unsigned home,unsigned version) {
    IO80211AWDLProtocol &v=p;
    auto query=[&](auto field,auto get,const auto &expected) {
        struct Range { uint8_t pre[4]; decltype(field) value; uint8_t post[4]; } buf;
        memset(&buf,0x55,sizeof(buf));
        auto copy=buf;
        copy.value=expected;
        assert((v.*get)(&buf.value)==kIOReturnSuccess && !memcmp(&buf,&copy,sizeof(buf)));
        assert((v.*get)(nullptr)!=kIOReturnSuccess);
    };
    auto roundTrip=[&](auto value,auto set,auto get) {
        const auto untouched=value;
        assert((v.*set)(&value)==kIOReturnSuccess && !memcmp(&value,&untouched,sizeof(value)));
        value.version=1;
        query(value,get,value);
        auto failed=value;
        failed.version=2;
        assert((v.*set)(&failed)!=kIOReturnSuccess);
        assert((v.*set)(nullptr)!=kIOReturnSuccess);
        query(value,get,value);
    };
    apple80211_awdl_bssid cluster{version,{0,0x25,0,0xff,0x94,0x73},{0,0x25,0,0xff,0x94,0x74}};
    assert(v.setAWDL_BSSID(&cluster)==kIOReturnSuccess && !p.configured());
    apple80211_awdl_election_id id{version,430};
    assert(v.getAWDL_ELECTION_ID(&id)!=kIOReturnSuccess && id.election_id==430 && id.version==version);
    roundTrip(id,&IO80211AWDLProtocol::setAWDL_ELECTION_ID,&IO80211AWDLProtocol::getAWDL_ELECTION_ID);
    for (unsigned i=0;i<96;++i) {
        auto altered=cluster;
        reinterpret_cast<uint8_t *>(&altered)[4+i/8]^=uint8_t(1u<<(i%8));
        assert(v.setAWDL_BSSID(&altered)!=kIOReturnSuccess);
    }
    auto badID=id;
    badID.election_id=0x10000;
    assert(v.setAWDL_ELECTION_ID(&badID)!=kIOReturnSuccess);
    auto normal=id;
    normal.version=1;
    query(id,&IO80211AWDLProtocol::getAWDL_ELECTION_ID,normal);
    apple80211_awdl_election_metric metric{version,65,0,{}};
    roundTrip(metric,&IO80211AWDLProtocol::setAWDL_ELECTION_METRIC,&IO80211AWDLProtocol::getAWDL_ELECTION_METRIC);
    metric.explicitValue=2;
    assert(v.setAWDL_ELECTION_METRIC(&metric)!=kIOReturnSuccess);
    apple80211_awdl_master_channel desired{version,home};
    roundTrip(desired,&IO80211AWDLProtocol::setAWDL_MASTER_CHANNEL,&IO80211AWDLProtocol::getAWDL_MASTER_CHANNEL);
    desired.master_channel=0xffffffff;
    assert(v.setAWDL_MASTER_CHANNEL(&desired)!=kIOReturnSuccess);
    apple80211_awdl_sync_params params{version,16,16,16,110,0};
    auto kept=params;
    kept.availability_window_length=kept.availability_window_period=UINT32_MAX;
    kept.extension_length=kept.synchronization_frame_period=UINT32_MAX;
    assert(v.setAWDL_SYNC_PARAMS(&kept)!=kIOReturnSuccess);
    roundTrip(params,&IO80211AWDLProtocol::setAWDL_SYNC_PARAMS,&IO80211AWDLProtocol::getAWDL_SYNC_PARAMS);
    assert(v.setAWDL_SYNC_PARAMS(&kept)==kIOReturnSuccess);
    params.reserved=1;
    assert(v.setAWDL_SYNC_PARAMS(&params)==kIOReturnBadArgument);
    params.reserved=0;
    params.version=1;
    query(params,&IO80211AWDLProtocol::getAWDL_SYNC_PARAMS,params);
    apple80211_awdl_sync_channel_sequence slots{};
    slots.version=version;
    auto raw=reinterpret_cast<uint8_t *>(&slots);
    raw[5]=16;
    raw[6]=raw[7]=3;
    raw[9]=255;
    for (unsigned i=0;i<16;++i) {
        auto *slot=raw+12+12*i;
        slot[0]=1;
        slot[4]=uint8_t(home);
        slot[8]=home==6 ? 10 : 18;
    }
    auto expected=slots;
    expected.version=1;
    memset(raw+OrchardActiveSequenceBytes,0xa5,sizeof(slots)-OrchardActiveSequenceBytes);
    const auto original=slots;
    assert(v.setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(&slots)==kIOReturnSuccess);
    assert(!memcmp(&slots,&original,sizeof(slots)));
    for (unsigned pos=4;pos<OrchardActiveSequenceBytes;++pos) {
        raw[pos]^=0x40;
        assert(v.setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(&slots)!=kIOReturnSuccess);
        raw[pos]^=0x40;
    }
    query(slots,&IO80211AWDLProtocol::getAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE,expected);
    apple80211_awdl_election_rssi_thresholds rssi{version,{0,0,0,-70}};
    roundTrip(rssi,&IO80211AWDLProtocol::setAWDL_ELECTION_RSSI_THRESHOLDS,
              &IO80211AWDLProtocol::getAWDL_ELECTION_RSSI_THRESHOLDS);
    for (unsigned i=0;i<4;++i) for (int n:{-128,1}) {
        auto invalid=rssi;
        invalid.levels[i]=n;
        assert(v.setAWDL_ELECTION_RSSI_THRESHOLDS(&invalid)!=kIOReturnSuccess);
    }
    apple80211_awdl_min_rate rate{version,12,{}};
    roundTrip(rate,&IO80211AWDLProtocol::setAWDL_MIN_RATE,&IO80211AWDLProtocol::getAWDL_MIN_RATE);
    rate.min_rate=11;
    assert(v.setAWDL_MIN_RATE(&rate)!=kIOReturnSuccess);
    apple80211_awdl_presence_mode presence{version,4};
    roundTrip(presence,&IO80211AWDLProtocol::setAWDL_PRESENCE_MODE,&IO80211AWDLProtocol::getAWDL_PRESENCE_MODE);
    apple80211_awdl_af_tx_mode tx{version,0};
    roundTrip(tx,&IO80211AWDLProtocol::setAWDL_AF_TX_MODE,&IO80211AWDLProtocol::getAWDL_AF_TX_MODE);
    tx.mode=1;
    assert(v.setAWDL_AF_TX_MODE(&tx)!=kIOReturnSuccess);
    apple80211_awdl_cap caps{1,0};
    query(caps,&IO80211AWDLProtocol::getAWDL_AF_SECONDARY_PAYLOAD_CAPABILITIES,caps);
    apple80211_awdl_sync_state local{version,1,{},{},0,0};
    memcpy(local.master,p.portAddress(1),6);
    assert(!p.configured());
    for (unsigned bit=0;bit<48;++bit) {
        auto other=local;
        other.master[bit/8]^=uint8_t(1u<<(bit%8));
        assert(v.setAWDL_SYNC_STATE(&other)!=kIOReturnSuccess && !p.configured());
    }
    assert(v.setAWDL_SYNC_STATE(&local)==kIOReturnSuccess && p.configured());
    apple80211_awdl_sync_enabled enable{version,0,1};
    assert(v.setAWDL_SYNC_ENABLED(&enable)==kIOReturnNotReady && p.configured());
    enable.enabled=2;
    assert(v.setAWDL_SYNC_ENABLED(&enable)==kIOReturnBadArgument && p.configured());
    assert(v.getAWDL_SYNC_ENABLED(&enable)==kIOReturnSuccess && !enable.enabled);
    assert(v.setAWDL_SYNC_ENABLED(&enable)==kIOReturnSuccess && !p.configured());
    assert(v.setAWDL_SYNC_STATE(&local)==kIOReturnSuccess && p.configured());
    p.setupBlocked=122;
    assert(v.getAWDL_ELECTION_ID(&id)!=kIOReturnSuccess);
    assert(v.setAWDL_ELECTION_ID(&id)!=kIOReturnSuccess);
    p.setupBlocked=0;
    assert(v.getAWDL_ELECTION_ID(&id)==kIOReturnSuccess && id.election_id==430);
}
