// SPDX-License-Identifier: GPL-2.0-only
#pragma once

typedef struct {
    /* Zero period means absolute. For a narrow counter the lower edge is
     * in (0,period] and the upper edge may extend into the following turn. */
    t_u64 early_ns, late_ns, period_ns;
} orchard_rx_stamp;

/* Optional 8897 RX evidence, not a request for extra headers. The base
 * ToA/ToD pair and a PCIe dequeue time cannot serve as a TSF. No
 * association, peer binding or clock calibration is inferred here. */
static inline int orchard_rx_timestamp(const t_u8 *raw, unsigned bytes, orchard_rx_stamp *out)
{
    if (!raw || !out || bytes!=12 ||
        (raw[11]!=2 && raw[11]!=3) || (raw[10]!=1 && raw[10]!=2)) return 0;
    /* First bit of MPDU, reported accuracy, us or ns.
     * Read wire bytes rather than relying on packed C bit-field layout. */
    t_u64 tick=0;
    for (unsigned i=0;i<8;++i) tick|=(t_u64)raw[i]<<(8*i);
    const t_u64 error=raw[8]|((t_u64)raw[9]<<8), scale=raw[10]==1 ? 1000 : 1;
    const t_u64 wrap=raw[11]==3 ? ((t_u64)1<<32) : 0;
    if (wrap) {
        /* Reject nonzero unused bits. Keep the complete uncertainty
         * interval even if it straddles the narrow counter's zero. */
        if (tick>=wrap) return 0;
        if (tick<=error) tick+=wrap;
    }
    const t_u64 limit=~(t_u64)0/scale;
    if (!error || tick<=error || tick>=limit-error) return 0;
    const t_u64 early=(tick-error)*scale, late=(tick+error+1)*scale;
    if (late-early>1000000) return 0;
    *out=(orchard_rx_stamp){early,late,wrap*scale};
    return 1;
}
