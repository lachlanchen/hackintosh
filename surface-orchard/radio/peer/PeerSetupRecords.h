// SPDX-License-Identifier: GPL-2.0-only
#pragma once

// 24G720 records only. The checked Apple setup code reads and writes the
// fields below, not the shorter or wider fallback SDK declarations.
struct apple80211_awdl_sync_params {
    uint32_t version, availability_window_length, availability_window_period;
    uint32_t extension_length, synchronization_frame_period, reserved;
} __attribute__((packed));

struct apple80211_awdl_election_metric {
    uint32_t version, metric;
    uint8_t explicitValue, padding[3];
} __attribute__((packed));

struct apple80211_awdl_election_rssi_thresholds {
    uint32_t version;
    int32_t levels[4];
} __attribute__((packed));

struct apple80211_awdl_af_tx_mode {
    uint32_t version, mode;
} __attribute__((packed));

struct apple80211_awdl_min_rate {
    uint32_t version;
    uint8_t min_rate, padding[3];
} __attribute__((packed));

struct apple80211_awdl_sync_state {
    uint32_t version, state;
    uint8_t master[6], padding[2];
    uint32_t mode, reserved;
} __attribute__((packed));
