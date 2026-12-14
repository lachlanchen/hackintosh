/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "InfraredFrame.h"

enum { OCIRTableBase=0x1500, OCIRLaneRegister=0x004 };

/* The single-camera trial owns only channel 0 and receiver 2. These
 * snapshots are taken with the PCI provider open and the video lock held. */
static inline bool oc_ir_channels(const oc_dev *d,bool active)
{
    if (!d || !d->reg[kOCRegionCIO2] || d->regLen[kOCRegionCIO2]!=65536 ||
        d->quarantine || d->master!=active) return false;
    for (unsigned i=0;i<20;++i) {
        const uint32_t state=oc_rd(d,kOCRegionCIO2,OC_CIO2_CDMAC0(i));
        if (state==UINT32_MAX || !!(state&OC_CIO2_CDMAC0_DMA_EN)!=(active && i==0))
            return false;
    }
    for (unsigned i=0;i<4;++i) {
        const uint32_t base=OC_CIO2_PIPE_BASE(i), expected=active && i==2;
        if (oc_rd(d,kOCRegionCIO2,base+OC_CIO2_CSIRX_ENABLE)!=expected ||
            oc_rd(d,kOCRegionCIO2,base+OC_CIO2_MIPIBE_ENABLE)!=expected) return false;
    }
    return true;
}

static inline bool oc_ir_owns_table(const oc_cio2 *ring)
{
    if (!ring->fbpt.valid || !ring->fbpt.pa || ring->fbpt.pages!=1) return false;
    const uint64_t address=ring->fbpt.pa[0];
    return address && address<(1ull<<39) && !(address&4095) &&
           oc_rd(ring->dev,kOCRegionCIO2,OCIRTableBase)==(address>>12);
}

static inline bool oc_ir_receiving(const oc_cio2 *ring)
{
    if (!ring || !ring->running || ring->errors || ring->port!=2 || ring->lanes!=1 ||
        ring->nbuf!=OCIRSlots || !oc_ir_channels(ring->dev,true) || !oc_ir_owns_table(ring)) return false;
    const oc_dev *d=ring->dev;
    return oc_rd(d,kOCRegionCIO2,OC_CIO2_PIPE_BASE(2)+OCIRLaneRegister)==1 &&
           oc_rd(d,kOCRegionCIO2,OC_CIO2_INT_EN)==0;
}

/* Do not clear an unknown pointer. A halt alone does not prove that
 * another channel, backend or input is inactive. */
static inline bool oc_ir_detach_table(oc_cio2 *ring)
{
    if (!ring || ring->running || !oc_ir_channels(ring->dev,false) || !oc_ir_owns_table(ring)) return false;
    oc_dev *d=ring->dev;
    const uint32_t state=oc_rd(d,kOCRegionCIO2,OC_CIO2_CDMAC0(0));
    if (state==UINT32_MAX || (state&OC_CIO2_CDMAC0_DMA_EN) ||
        !(state&OC_CIO2_CDMAC0_DMA_HALTED)) return false;
    oc_wr(d,kOCRegionCIO2,OCIRTableBase,0);
    return oc_rd(d,kOCRegionCIO2,OCIRTableBase)==0 && oc_ir_channels(d,false);
}
