// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifdef KERNEL
#error "Use the target IO80211 protocol in kernel builds"
#endif
struct apple80211_awdl_sync_enabled;
struct apple80211_awdl_sync_params;
struct apple80211_awdl_sync_state;
struct apple80211_awdl_presence_mode;
struct apple80211_awdl_master_channel;
struct apple80211_awdl_sync_channel_sequence;
struct IO80211AWDLProtocol {
#ifdef ORCHARD_PEER_SETUP
    virtual IOReturn setAWDL_BSSID(apple80211_awdl_bssid *p) = 0;
    virtual IOReturn setAWDL_ELECTION_ID(apple80211_awdl_election_id *p) = 0;
    virtual IOReturn getAWDL_ELECTION_ID(apple80211_awdl_election_id *p) = 0;
    virtual IOReturn setAWDL_ELECTION_METRIC(apple80211_awdl_election_metric *p) = 0;
    virtual IOReturn getAWDL_ELECTION_METRIC(apple80211_awdl_election_metric *p) = 0;
    virtual IOReturn setAWDL_ELECTION_RSSI_THRESHOLDS(apple80211_awdl_election_rssi_thresholds *p) = 0;
    virtual IOReturn getAWDL_ELECTION_RSSI_THRESHOLDS(apple80211_awdl_election_rssi_thresholds *p) = 0;
    virtual IOReturn setAWDL_MIN_RATE(apple80211_awdl_min_rate *p) = 0;
    virtual IOReturn getAWDL_MIN_RATE(apple80211_awdl_min_rate *p) = 0;
    virtual IOReturn setAWDL_AF_TX_MODE(apple80211_awdl_af_tx_mode *p) = 0;
    virtual IOReturn getAWDL_AF_TX_MODE(apple80211_awdl_af_tx_mode *p) = 0;
    virtual IOReturn getAWDL_AF_SECONDARY_PAYLOAD_CAPABILITIES(apple80211_awdl_cap *p) = 0;
#endif
    virtual IOReturn getAWDL_SYNC_ENABLED(apple80211_awdl_sync_enabled *) = 0;
    virtual IOReturn getAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *) = 0;
    virtual IOReturn getAWDL_SYNC_STATE(apple80211_awdl_sync_state *) = 0;
    virtual IOReturn getAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *) = 0;
    virtual IOReturn getAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *) = 0;
    virtual IOReturn getAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *) = 0;
    virtual IOReturn setAWDL_SYNC_ENABLED(apple80211_awdl_sync_enabled *) = 0;
    virtual IOReturn setAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *) = 0;
    virtual IOReturn setAWDL_SYNC_STATE(apple80211_awdl_sync_state *) = 0;
    virtual IOReturn setAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *) = 0;
    virtual IOReturn setAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *) = 0;
    virtual IOReturn setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *) = 0;
};
