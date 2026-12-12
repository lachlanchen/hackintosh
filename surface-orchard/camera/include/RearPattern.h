#pragma once
#include "oc_cio2.h"
#include "OrchardBarStrip.h"

/* CAMR SSDB: link 0, four lanes. Candidate OV8865 SVGA RAW10 test mode.
 * The larger 1632 x 1224 mode exceeds this driver's 2 MiB allocation cap. */
enum { OCRearWidth=800, OCRearHeight=600, OCRearLinkHz=360000000, OCRearSlots=6 };

static inline int oc_rear_prepare(oc_cio2 *ring, oc_dev *dev)
{
    return oc_cio2_setup(ring,dev,0,4,OCRearLinkHz,OCRearWidth,OCRearHeight,OCRearSlots);
}

/* Return only a pass/fail bit. Require eight distinct solid colour bars,
 * consistent at several heights, without assuming horizontal orientation. */
static inline bool oc_rear_bars(const oc_cio2 *ring, const oc_cio2_frame *f)
{
    if (!ring || !f || !ring->dev || ring->running || ring->errors ||
        ring->port!=0 || ring->lanes!=4 || ring->link_freq!=OCRearLinkHz ||
        ring->width!=OCRearWidth || ring->height!=OCRearHeight ||
        ring->bpl!=oc_cio2_bpl(OCRearWidth) || ring->frame_bytes!=ring->bpl*OCRearHeight ||
        ring->nbuf!=OCRearSlots || f->slot>=OCRearSlots || f->buf!=f->slot ||
        (f->ctrl&1) || !f->data || f->bytes!=ring->frame_bytes) return false;
    const oc_dma *buffer=&ring->buf[f->buf];
    if (!buffer->valid || buffer->va!=f->data || buffer->bytes!=f->bytes) return false;
#ifdef ORCHARD_FIXED_FRAME
    if (ring->dev->master || ring->dev->quarantine) return false;
#endif
    unsigned seen=0;
    for (unsigned bar=0;bar<8;++bar) {
        unsigned reference[4]={0}, code=0;
        for (unsigned y=24;y<OCRearHeight;y+=50) {
            const uint8_t *row=f->data+y*ring->bpl;
            for (unsigned x=100*bar+20;x<100*bar+100;x+=30) {
                unsigned b=oc_bar_sample(row,x), g1=oc_bar_sample(row,x+1);
                unsigned g2=oc_bar_sample(row+ring->bpl,x), r=oc_bar_sample(row+ring->bpl,x+1);
                unsigned channels[]={b,g1,r,g2};
                for (unsigned i=0;i<4;++i) {
                    unsigned v=channels[i];
                    if (v>256 && v<768) return false;
                    if (y==24 && x==100*bar+20) {
                        reference[i]=v;
                        if (v>=768) code|=1u<<i;
                    }
                    if (v>reference[i]+64 || reference[i]>v+64) return false;
                }
            }
        }
        if (((code>>1)^(code>>3))&1u) return false;
        seen|=1u<<(code&7u);
    }
    return seen==0xff;
}
