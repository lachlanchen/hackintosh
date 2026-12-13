/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "InfraredFrame.h"
#include "OrchardBarStrip.h"

static inline int oc_ir_prepare(oc_cio2 *ring, oc_dev *dev)
{
    return oc_cio2_setup(ring,dev,2,1,319200000,OCIRWidth,OCIRHeight,OCIRSlots);
}

/* Narrow expected signature, not a classifier for a normal scene. The
 * sensor must independently confirm the vertical test mode before and
 * after capture. No pixels or image-dependent statistics leave the driver. */
static inline bool oc_ir_bars(const oc_cio2 *ring,const oc_cio2_frame *f)
{
    if (!f || f->bytes!=OCIRBytes || !oc_ir_table(ring,f)) return false;
    /* Eight 80-column bars. Ignore edges, allow two-by-two test colour
     * phase within each bar, and require strong contrast across bars. */
    unsigned previous[4]={0},edges=0,low=1023,high=0;
    for (unsigned bar=0;bar<8;++bar) {
        unsigned reference[4]={0},different=0;
        for (unsigned i=0;i<4;++i) {
            unsigned v=oc_bar_sample(f->data+(i/2)*OCIRStride,bar*80+32+(i&1));
            if (v<low) low=v;
            if (v>high) high=v;
            if (bar && (v+48<previous[i] || previous[i]+48<v)) different=1;
            previous[i]=reference[i]=v;
        }
        edges+=different;
        for (unsigned y=0;y<OCIRHeight;++y) {
            const uint8_t *row=f->data+y*OCIRStride;
            for (unsigned x=bar*80+12;x<bar*80+68;++x) {
                unsigned v=oc_bar_sample(row,x),ref=reference[2*(y&1)+(x&1)];
                if (v+16<ref || ref+16<v) return false;
            }
        }
    }
    return edges==7 && high-low>=512;
}
