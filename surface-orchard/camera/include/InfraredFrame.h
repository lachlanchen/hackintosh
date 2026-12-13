/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "oc_fbpt.h"
#include "oc_isp.h"

enum { OCIRSlots=6, OCIRAllocations=3+2*OCIRSlots };

static inline const oc_dma *oc_ir_buffer(const oc_cio2 *ring,unsigned index)
{
    if (!ring) return NULL;
    if (index==0) return &ring->fbpt;
    if (index==1) return &ring->dummy_page;
    if (index==2) return &ring->dummy_lop;
    if (index>=OCIRAllocations) return NULL;
    const unsigned slot=(index-3)/2;
    return (index&1) ? &ring->lop[slot][0] : &ring->buf[slot];
}

/* Private, one-shot ring only. Validate the software record before reading
 * the descriptor or list pages. All destinations, including scratch pages,
 * must be disjoint in both the CPU and the receiver's address spaces. */
static inline bool oc_ir_buffers(const oc_cio2 *ring)
{
    if (!ring || !ring->dev || ring->running || ring->errors || ring->port!=2 ||
        ring->lanes!=1 || ring->link_freq!=319200000 || ring->width!=OCIRWidth ||
        ring->height!=OCIRHeight || ring->bpl!=OCIRStride || ring->frame_bytes!=OCIRBytes ||
        ring->nbuf!=OCIRSlots || ring->pages!=98 || ring->lops!=1) return false;
#ifdef ORCHARD_FIXED_FRAME
    if (ring->dev->master || ring->dev->quarantine) return false;
#endif
#ifdef ORCHARD_NATIVE_FIELD
    if (ring->segmented) return false;
#endif
    for (unsigned i=0;i<OCIRAllocations;++i) {
        const oc_dma *b=oc_ir_buffer(ring,i);
        const bool image=i>=4 && !(i&1);
        if (!b->valid || !b->pa || !b->va || ((uintptr_t)b->va&3) ||
            b->pages!=(image ? 98u : 1u) || b->bytes!=(image ? OCIRBytes : 4096)) return false;
        if ((uintptr_t)b->va>UINTPTR_MAX-(4096u*b->pages-1u)) return false;
        for (unsigned j=0;j<=i;++j) {
            const oc_dma *other=oc_ir_buffer(ring,j);
            const uintptr_t x=(uintptr_t)b->va,y=(uintptr_t)other->va;
            if (i!=j && (x<y ? y-x<4096u*b->pages : x-y<4096u*other->pages)) return false;
            for (unsigned k=0;k<b->pages;++k) {
                const uint64_t p=b->pa[k];
                if (!j && (!p || p>=(1ull<<39) || (p&4095))) return false;
                for (unsigned l=0;l<(j==i ? k : other->pages);++l)
                    if (p==other->pa[l]) return false;
            }
        }
    }
    return true;
}

/* Called only on CPU-owned, synchronized storage. A null frame checks
 * arming before DMA. Otherwise verify that the observed fourth full slot
 * still belongs to this exact buffer after the receiver has stopped. */
static inline bool oc_ir_table(const oc_cio2 *ring,const oc_cio2_frame *frame)
{
    if (!oc_ir_buffers(ring) || ring->frames!=(frame ? 1u : 0u)) return false;
    if (frame && (!frame->t_us || frame->slot<3 || frame->slot>=OCIRSlots ||
        frame->buf!=frame->slot || frame->bytes!=OCIRBytes ||
        frame->data!=ring->buf[frame->slot].va)) return false;
    const uint32_t pad=(uint32_t)(ring->dummy_page.pa[0]>>12);
    const uint32_t fallback=(uint32_t)(ring->dummy_lop.pa[0]>>12);
    const uint32_t *dummy=(const uint32_t *)(const void *)ring->dummy_lop.va;
    for (unsigned i=0;i<LOP_ENTRIES;++i)
        if (dummy[i]!=pad) return false;
    const fbpt_entry *list=(const fbpt_entry *)(const void *)ring->fbpt.va;
    /* The remaining hardware descriptors were never armed. */
    for (unsigned i=OCIRSlots*OC_CIO2_MAX_LOPS*sizeof(fbpt_entry);i<4096;++i)
        if (ring->fbpt.va[i]) return false;
    unsigned complete=0;
    for (unsigned slot=0;slot<OCIRSlots;++slot) {
        const fbpt_entry *d=list+slot*OC_CIO2_MAX_LOPS;
        const oc_dma *lop=&ring->lop[slot][0],*image=&ring->buf[slot];
        const uint32_t *pages=(const uint32_t *)(const void *)lop->va;
        if (d[0].first.first_page_offset || d[1].second.num_of_pages!=98 ||
            d[1].second.last_page_available_bytes!=((OCIRBytes-1)&4095) ||
            d[0].lop_page_addr!=(lop->pa[0]>>12)) return false;
        for (unsigned i=1;i<OC_CIO2_MAX_LOPS;++i)
            if (d[i].lop_page_addr!=fallback) return false;
        for (unsigned i=0;i<LOP_ENTRIES;++i)
            if (pages[i]!=(i<image->pages ? image->pa[i]>>12 : pad)) return false;
        const uint32_t ctrl=d[0].first.ctrl,bytes=d[1].second.num_of_bytes;
        if (!frame) {
            if (ctrl!=(FBPT_CTRL_VALID|FBPT_CTRL_IOC|FBPT_CTRL_IOS) || bytes ||
                d[0].first.frame_num || d[0].first.cur_line_num || d[1].second.timestamp) return false;
        } else {
            if (bytes>OCIRBytes) return false;
            const bool full=!(ctrl&FBPT_CTRL_VALID) && bytes==OCIRBytes;
            if (slot==frame->slot && (!full || complete!=3 || ctrl!=frame->ctrl ||
                d[0].first.frame_num!=frame->frame_num)) return false;
            if (full) ++complete;
        }
    }
    return true;
}
