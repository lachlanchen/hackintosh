// SPDX-License-Identifier: GPL-2.0-only
#pragma once

// The firmware can report a channel separately from the beacon. MLAN's
// command builder and association reply use the DS field, not row->channel.
// Leave the original IE bytes, DS element ID and length untouched.
static inline int orchard_band_channel(t_u16 band, t_u32 channel)
{
    if (band == BAND_G)
        return channel >= 1 && channel <= 14;
    if (band != BAND_A)
        return 0;
    return (channel >= 36 && channel <= 64 && !(channel % 4)) ||
           (channel >= 100 && channel <= 144 && !(channel % 4)) ||
           (channel >= 149 && channel <= 165 && channel % 4 == 1);
}

static inline void orchard_scan_channel(BSSDescriptor_t *row, t_u16 band, t_u8 channel)
{
    IEEEtypes_DsParamSet_t *ds = &row->phy_param_set.ds_param_set;
    if (row->channel) {
        // An off-channel result must not silently change a selected AP.
        if (channel && row->channel != channel)
            row->channel = 0;
        return;
    }
    row->channel = channel;
    if (!ds->element_id && !ds->len && !ds->current_chan && orchard_band_channel(band, channel))
        ds->current_chan = channel;
}

static inline int orchard_station_channel(const BSSDescriptor_t *row)
{
    if (!row || !orchard_band_channel(row->bss_band, row->channel))
        return 0;
    const IEEEtypes_DsParamSet_t *ds = &row->phy_param_set.ds_param_set;
    return ds->current_chan == row->channel &&
           ((!ds->element_id && !ds->len) || (ds->element_id == DS_PARAM_SET && ds->len == 1));
}
