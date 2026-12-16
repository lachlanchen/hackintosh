// SPDX-License-Identifier: GPL-2.0-only
#pragma once

/* Shared storage only. C++ keeps the two request addresses alive; the
 * C worker alone may issue commands or inspect the adapter. */
typedef struct {
    t_u64 epoch, association, before_ns, after_ns, tsf_us;
    t_u8 channel, bssid[6];
    const mlan_ioctl_req *request;
    const mlan_ds_misc_cfg *result;
    t_ptr token;
} orchard_clock_sample;

typedef struct {
    orchard_clock_sample sample;
    mlan_ioctl_req request;
    mlan_ds_misc_cfg result;
} orchard_clock_io;

typedef struct {
    orchard_clock_io io[2];
    struct _mlan_adapter *adapter;
    t_ptr sequence;
    unsigned issued, discard, consumed;
} orchard_clock_pair;
