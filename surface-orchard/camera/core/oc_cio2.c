#include "oc_cio2.h"

#if defined(ORCHARD_FIXED_FRAME) && defined(KERNEL)
#include <libkern/libkern.h>
#define atomic_thread_fence(order) __atomic_thread_fence(order)
#define memory_order_release __ATOMIC_RELEASE
#define memory_order_acquire __ATOMIC_ACQUIRE
#define memory_order_seq_cst __ATOMIC_SEQ_CST
#define fprintf(stream, ...) printf(__VA_ARGS__)
#else
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#endif

/* Register map: drivers/media/pci/intel/ipu3/ipu3-cio2.h */
#define PIPE_BASE(n)                 ((n) * 0x0400u)
#define CSIRX_ENABLE                 0x000u
#define CSIRX_NOF_ENABLED_LANES      0x004u
#define CSIRX_STATUS                 0x018u
#define CSIRX_STATUS_DLANE_HS        0x01cu
#define CSIRX_STATUS_DLANE_LP        0x020u
#define CSIRX_DLY_CNT_TERMEN(l)      (0x2cu + 8u * (unsigned)(l))
#define CSIRX_DLY_CNT_SETTLE(l)      (0x30u + 8u * (unsigned)(l))
#define CSIRX_DLY_CNT_TERMEN_CLANE   0x24u
#define CSIRX_DLY_CNT_SETTLE_CLANE   0x28u
#define MIPIBE_ENABLE                0x100u
#define MIPIBE_STATUS                0x104u
#define MIPIBE_COMP_FORMAT(vc)       (0x108u + 4u * (vc))
#define MIPIBE_FORCE_RAW8            0x120u
#define MIPIBE_IRQ_STATUS            0x124u
#define MIPIBE_GLOBAL_LUT_DISREGARD  0x168u
#define MIPIBE_SP_LUT_ENTRY(vc)      (0x174u + 4u * (vc))
#define MIPIBE_LP_LUT_ENTRY(m)       (0x184u + 4u * (m))
#define IRQCTRL_EDGE                 0x300u
#define IRQCTRL_MASK                 0x304u
#define IRQCTRL_STATUS               0x308u
#define IRQCTRL_CLEAR                0x30cu
#define IRQCTRL_ENABLE               0x310u
#define IRQCTRL_LEVEL_NOT_PULSE      0x314u
#define FB_HPLL_FREQ                 0x1008u
#define ISCLK_RATIO                  0x100cu
#define CGC                          0x1400u
#define D0I3C                        0x1408u
#define D0I3C_I3                     (1u << 2)
#define D0I3C_RR                     (1u << 3)
#define INT_STS                      0x1414u
#define INT_STS_EXT_OE               0x1418u
#define INT_EN                       0x1420u
#define INT_EN_EXT_OE                0x1424u
#define PBM_ARB_CTRL                 0x1460u
#define PBM_WMCTRL1                  0x1464u
#define PBM_WMCTRL2                  0x1468u
#define PBM_FOPN_ABORT               0x1474u
#define LTRCTRL                      0x1480u
#define LTRVAL23                     0x1484u
#define LTRVAL01                     0x1488u
#define CDMABA(n)                    (0x1500u + 0x10u * (n))
#define CDMARI(n)                    (0x1504u + 0x10u * (n))
#define CDMAC0(n)                    (0x1508u + 0x10u * (n))
#define CDMAC1(n)                    (0x150cu + 0x10u * (n))
#define PXM_PXF_FMT_CFG0(n)          (0x1700u + 0x30u * (n))
#define PXM_FRF_CFG(n)               (0x1720u + 0x30u * (n))
#define PXM_SID2BID0(n)              (0x1724u + 0x30u * (n))
#define INT_STS_EXT_IE               0x17e4u
#define INT_EN_EXT_IE                0x17e8u

#define CDMAC0_DMA_INTR_ON_FS        (1u << 26)
#define CDMAC0_DMA_INTR_ON_FE        (1u << 27)
#define CDMAC0_FBPT_UPDATE_FIFO_FULL (1u << 28)
#define CDMAC0_DMA_EN                (1u << 30)
#define CDMAC0_DMA_HALTED            (1u << 31)
#define PXM_FRF_CFG_ABORT            (1u << 2)
#define FBPT_CTRL_VALID              (1u << 0)
#define FBPT_CTRL_IOC                (1u << 1)
#define FBPT_CTRL_IOS                (1u << 2)
#define DMA_CHAN                     0u
#define NUM_DMA_CHAN                 20u
#define NUM_PORTS                    4u
#define LOP_ENTRIES                  1024u
#define MIPI_RAW10                   0x2bu

typedef struct __attribute__((packed)) fbpt_entry {
    union {
        struct __attribute__((packed)) {
            uint32_t ctrl;
            uint16_t cur_line_num;
            uint16_t frame_num;
            uint32_t first_page_offset;
        } first;
        struct __attribute__((packed)) {
            uint32_t timestamp;
            uint32_t num_of_bytes;
            uint16_t last_page_available_bytes;
            uint16_t num_of_pages;
        } second;
    };
    uint32_t lop_page_addr;
} fbpt_entry;

_Static_assert(sizeof(fbpt_entry) == 16, "FBPT entry must be 16 bytes");

static uint32_t rd(const oc_cio2 *c, uint32_t off) { return oc_rd(c->dev, kOCRegionCIO2, off); }
static void wr(const oc_cio2 *c, uint32_t off, uint32_t v) { oc_wr(c->dev, kOCRegionCIO2, off, v); }
static uint32_t pfn(uint64_t a) { return (uint32_t)(a >> 12); }

#ifndef ORCHARD_FIXED_FRAME
static int find_pm_cap(oc_dev *d)
{
    uint32_t status = 0, ptr = 0;
    oc_cfg_read(d, 0x06, 2, &status);
    if (!(status & 0x10))
        return -1;
    oc_cfg_read(d, 0x34, 1, &ptr);
    for (int i = 0; i < 48 && ptr >= 0x40; i++) {
        uint32_t id = 0, next = 0;
        oc_cfg_read(d, ptr & ~3u, 1, &id);
        oc_cfg_read(d, (ptr & ~3u) + 1, 1, &next);
        if (id == 0x01)
            return (int)(ptr & ~3u);
        ptr = next;
    }
    return -1;
}

void oc_cio2_print_pci(oc_dev *d)
{
    uint32_t id = 0, cmd = 0, sts = 0, pmcsr = 0;
    oc_cfg_read(d, 0x00, 4, &id);
    oc_cfg_read(d, 0x04, 2, &cmd);
    oc_cfg_read(d, 0x06, 2, &sts);
    int pm = find_pm_cap(d);
    if (pm >= 0)
        oc_cfg_read(d, (uint32_t)pm + 4, 2, &pmcsr);
    printf("  CIO2 PCI id=%08x cmd=%04x (mem=%u master=%u intx-off=%u) status=%04x pmcap=%02x D%u\n",
           id, cmd, cmd & 2 ? 1 : 0, cmd & 4 ? 1 : 0, cmd & 0x400 ? 1 : 0, sts, pm < 0 ? 0 : pm, pmcsr & 3);
    printf("  CIO2 BAR0 phys=%#llx len=%#llx D0I3C=%08x INT_STS=%08x CDMAC0[0]=%08x\n",
           d->regPhys[kOCRegionCIO2], d->regLen[kOCRegionCIO2], oc_rd(d, kOCRegionCIO2, D0I3C),
           oc_rd(d, kOCRegionCIO2, INT_STS), oc_rd(d, kOCRegionCIO2, CDMAC0(0)));
}

int oc_cio2_power_up(oc_dev *d)
{
    uint32_t id = 0;
    if (oc_cfg_read(d, 0x00, 4, &id) || id != 0x9d328086) {
        fprintf(stderr, "cio2: unexpected PCI id %08x\n", id);
        return -1;
    }
    int pm = find_pm_cap(d);
    if (pm >= 0) {
        uint32_t pmcsr = 0;
        oc_cfg_read(d, (uint32_t)pm + 4, 2, &pmcsr);
        if (pmcsr & 3) {
            oc_cfg_write(d, (uint32_t)pm + 4, 2, pmcsr & ~3u);
            oc_sleep_us(10000);
            oc_cfg_read(d, (uint32_t)pm + 4, 2, &pmcsr);
            if (pmcsr & 3) {
                fprintf(stderr, "cio2: device stuck in D%u\n", pmcsr & 3);
                return -1;
            }
        }
    }
    oc_mem_enable(d, true);
    uint32_t cmd = 0;
    oc_cfg_read(d, 0x04, 2, &cmd);
    if (!(cmd & 2)) {
        fprintf(stderr, "cio2: memory decode did not enable (cmd %04x)\n", cmd);
        return -1;
    }
    /* Runtime resume as in Linux: leave D0i3 and request state restore. */
    oc_wr(d, kOCRegionCIO2, D0I3C, D0I3C_RR);
    oc_sleep_us(1000);
    if (oc_rd(d, kOCRegionCIO2, CDMAC0(0)) == 0xFFFFFFFFu) {
        fprintf(stderr, "cio2: registers read all-ones after power up\n");
        return -1;
    }
    return 0;
}

#endif

static fbpt_entry *slot_entries(const oc_cio2 *c, unsigned slot)
{
    return (fbpt_entry *)(void *)(c->fbpt.va + (size_t)slot * OC_CIO2_MAX_LOPS * sizeof(fbpt_entry));
}

static void arm_slot(oc_cio2 *c, unsigned slot)
{
    unsigned b = slot;
    volatile fbpt_entry *e = slot_entries(c, slot);
    e[0].first.first_page_offset = 0;
    e[1].second.num_of_bytes = 0;
    e[1].second.num_of_pages = (uint16_t)c->pages;
    size_t rem = c->frame_bytes & 0xfff;
    e[1].second.last_page_available_bytes = (uint16_t)((rem ? rem : 4096) - 1);
    unsigned i = 0;
    for (; i < c->lops; i++)
        e[i].lop_page_addr = pfn(c->lop[b][i].pa[0]);
    for (; i < OC_CIO2_MAX_LOPS; i++)
        e[i].lop_page_addr = pfn(c->dummy_lop.pa[0]);
    atomic_thread_fence(memory_order_release);
    e[0].first.ctrl = FBPT_CTRL_VALID | FBPT_CTRL_IOC | FBPT_CTRL_IOS;
    atomic_thread_fence(memory_order_seq_cst);
}

int oc_cio2_setup(oc_cio2 *c, oc_dev *d, unsigned port, unsigned lanes, long long link_freq,
                  unsigned width, unsigned height, unsigned nbuf)
{
    memset(c, 0, sizeof(*c));
    c->dev = d;
    c->port = port;
    c->lanes = lanes;
    c->link_freq = link_freq;
    c->width = width;
    c->height = height;
    c->bpl = oc_cio2_bpl(width);
    c->frame_bytes = (size_t)c->bpl * height;
    c->pages = (unsigned)((c->frame_bytes + 4095) / 4096);
    c->lops = (c->pages + 1 + LOP_ENTRIES - 1) / LOP_ENTRIES;
    c->nbuf = nbuf < 2 ? 2 : (nbuf > OC_CIO2_MAX_BUFS ? OC_CIO2_MAX_BUFS : nbuf);
#ifdef ORCHARD_NATIVE_FIELD
    if (c->frame_bytes>2*1024*1024) {
        if (port!=1 || lanes!=2 || width!=2560 || height!=1920 || nbuf!=8 ||
            c->frame_bytes!=OCFullParts*OCPartBytes || c->pages!=OCFullParts*OCPartPages ||
            c->lops!=2) return -1;
        c->segmented=true;
    }
#endif
    if (port >= NUM_PORTS || lanes < 1 || lanes > 4 || c->lops > OC_CIO2_MAX_LOPS) {
        fprintf(stderr, "cio2: bad geometry\n");
        return -1;
    }
    if (oc_dma_alloc(d, 4096, &c->fbpt) || oc_dma_alloc(d, 4096, &c->dummy_page) ||
        oc_dma_alloc(d, 4096, &c->dummy_lop))
        goto fail;
    uint32_t *dl = (uint32_t *)(void *)c->dummy_lop.va;
    for (unsigned i = 0; i < LOP_ENTRIES; i++)
        dl[i] = pfn(c->dummy_page.pa[0]);
    for (unsigned b = 0; b < c->nbuf; b++) {
#ifdef ORCHARD_NATIVE_FIELD
        if (c->segmented) {
            for (unsigned part=0;part<OCFullParts;++part) {
                oc_dma *mem=part ? &c->tail[b][part-1] : &c->buf[b];
                if (oc_dma_alloc(d,OCPartBytes,mem) || !mem->valid || mem->pages!=OCPartPages)
                    goto fail;
            }
        } else
#endif
        if (oc_dma_alloc(d, c->frame_bytes, &c->buf[b]))
            goto fail;
        for (unsigned l = 0; l < c->lops; l++) {
            if (oc_dma_alloc(d, 4096, &c->lop[b][l]))
                goto fail;
            uint32_t *lop = (uint32_t *)(void *)c->lop[b][l].va;
            for (unsigned j = 0; j < LOP_ENTRIES; j++) {
                unsigned page = l * LOP_ENTRIES + j;
#ifdef ORCHARD_NATIVE_FIELD
                if (c->segmented && page<c->pages) {
                    const unsigned part=page/OCPartPages;
                    const oc_dma *mem=part ? &c->tail[b][part-1] : &c->buf[b];
                    lop[j]=pfn(mem->pa[page%OCPartPages]);
                    continue;
                }
#endif
                lop[j] = pfn(page < c->pages ? c->buf[b].pa[page] : c->dummy_page.pa[0]);
            }
        }
    }
    memset(c->fbpt.va, 0, 4096);
    /* Give each active descriptor its own frame until the reader returns it. */
    for (unsigned s = 0; s < c->nbuf; s++)
        arm_slot(c, s);
    c->next_slot = 0;
    return 0;
fail:
    oc_cio2_release(c);
    return -1;
}

static int rx_timing(int a, int b, long long freq, int def)
{
    const int accinv = 16;
    const int uiinv = 500000000;
    freq >>= 8;
    if (freq <= 0 || freq > 0x7fffffff)
        return def;
    int r = accinv * b * (uiinv >> 8);
    r = r / (int)freq;
    r += accinv * a;
    return r;
}

int oc_cio2_start(oc_cio2 *c)
{
    const uint32_t q = PIPE_BASE(c->port);
    int clk_termen = rx_timing(0, 0, c->link_freq, 0x4);
    int clk_settle = rx_timing(95, -8, c->link_freq, 0x570);
    int dat_termen = rx_timing(0, 0, c->link_freq, 0x4);
    int dat_settle = rx_timing(85, -2, c->link_freq, 0x570);

    wr(c, q + CSIRX_DLY_CNT_TERMEN_CLANE, (uint32_t)clk_termen);
    wr(c, q + CSIRX_DLY_CNT_SETTLE_CLANE, (uint32_t)clk_settle);
    for (unsigned i = 0; i < c->lanes; i++) {
        wr(c, q + CSIRX_DLY_CNT_TERMEN(i), (uint32_t)dat_termen);
        wr(c, q + CSIRX_DLY_CNT_SETTLE(i), (uint32_t)dat_settle);
    }
    wr(c, PBM_WMCTRL1, 4u | (16u << 8) | (21u << 16));
    wr(c, PBM_WMCTRL2, 40u | (22u << 8) | (2u << 16) | (1u << 24) | (1u << 29));
    wr(c, PBM_ARB_CTRL, 0u | (1u << 7) | (2u << 8) | (480u << 16));
    wr(c, q + CSIRX_STATUS_DLANE_HS, 0xff);
    wr(c, q + CSIRX_STATUS_DLANE_LP, 0xffffff);
    wr(c, FB_HPLL_FREQ, 0x2);
    wr(c, ISCLK_RATIO, 0xc);
    for (unsigned i = 0; i < 4; i++)
        wr(c, q + MIPIBE_SP_LUT_ENTRY(i), 1);
    for (unsigned i = 0; i < 16; i++)
        wr(c, q + MIPIBE_LP_LUT_ENTRY(i), 1);
    wr(c, q + MIPIBE_GLOBAL_LUT_DISREGARD, 1);

    /* Error/status sources as in Linux, but the top-level interrupt stays off: we poll. */
    wr(c, INT_EN_EXT_IE, 0xffffffffu);
    wr(c, q + IRQCTRL_MASK, 0x3ffff);
    wr(c, q + IRQCTRL_ENABLE, 0x3ffff);
    wr(c, q + IRQCTRL_EDGE, 0);
    wr(c, q + IRQCTRL_LEVEL_NOT_PULSE, 0);
    wr(c, INT_EN_EXT_OE, 0x8f0fffffu);
    wr(c, INT_EN, 0);

    wr(c, PXM_PXF_FMT_CFG0(c->port), (1u << 2) /* BPP_10 */ | 0u /* PCK_64B */);
    wr(c, q + MIPIBE_LP_LUT_ENTRY(0), (0u << 1) | (0u << 5) | (MIPI_RAW10 << 7));
    wr(c, q + MIPIBE_COMP_FORMAT(0), 0);
    wr(c, q + MIPIBE_FORCE_RAW8, 0);
    wr(c, PXM_SID2BID0(c->port), 0);
    wr(c, q + CSIRX_NOF_ENABLED_LANES, c->lanes);
    wr(c, CGC, (1u << 1) | (1u << 2) | (1u << 3) | (1u << 5) | (1u << 6) | (1u << 8) | (1u << 10) |
               (1u << 11) | (1u << 12) | (1u << 13) | (3u << 20) | (5u << 24));
    wr(c, LTRCTRL, 1u << 16);
    wr(c, LTRVAL01, (175u << 0) | (2u << 10) | (90u << 16) | (2u << 26));
    wr(c, LTRVAL23, (90u << 0) | (2u << 10) | (90u << 16) | (2u << 26));
    for (unsigned i = 0; i < NUM_DMA_CHAN; i++) {
        wr(c, CDMABA(i), 0);
        wr(c, CDMAC0(i), 0);
        wr(c, CDMAC1(i), 0);
    }

    if (oc_bus_master(c->dev, true)) {
        fprintf(stderr, "cio2: could not enable bus mastering\n");
        return -1;
    }
    wr(c, CDMABA(DMA_CHAN), pfn(c->fbpt.pa[0]));
    wr(c, CDMAC0(DMA_CHAN), (c->nbuf - 1) | (2u << 8) | CDMAC0_DMA_INTR_ON_FE |
                             CDMAC0_FBPT_UPDATE_FIFO_FULL | CDMAC0_DMA_EN | CDMAC0_DMA_INTR_ON_FS |
                             CDMAC0_DMA_HALTED);
    wr(c, CDMAC1(DMA_CHAN), 1u << 16);
    wr(c, PBM_FOPN_ABORT, 0);
    wr(c, PXM_FRF_CFG(c->port), (16u << 3) | (1u << 8) | (1u << 9) | (1u << 10));

    wr(c, q + IRQCTRL_CLEAR, 0x3ffff);
    wr(c, INT_STS_EXT_OE, 0xffffffffu);
    wr(c, INT_STS_EXT_IE, 0xffffffffu);
    wr(c, INT_STS, 0xffffffffu);

    wr(c, q + MIPIBE_ENABLE, 1);
    wr(c, q + CSIRX_ENABLE, 1);
    c->running = true;
    c->next_slot = 0;
    return 0;
}

void oc_cio2_dump(const oc_cio2 *c, const char *when)
{
    const uint32_t q = PIPE_BASE(c->port);
    fprintf(stderr,
            "cio2[%s]: INT_STS=%08x EXT_IE=%08x EXT_OE=%08x CSIRX_STATUS=%08x HS=%08x LP=%08x "
            "MIPIBE_STATUS=%08x MIPIBE_IRQ=%08x IRQCTRL=%08x CDMARI=%08x CDMAC0=%08x frames=%u\n",
            when, rd(c, INT_STS), rd(c, INT_STS_EXT_IE), rd(c, INT_STS_EXT_OE), rd(c, q + CSIRX_STATUS),
            rd(c, q + CSIRX_STATUS_DLANE_HS), rd(c, q + CSIRX_STATUS_DLANE_LP), rd(c, q + MIPIBE_STATUS),
            rd(c, q + MIPIBE_IRQ_STATUS), rd(c, q + IRQCTRL_STATUS), rd(c, CDMARI(DMA_CHAN)),
            rd(c, CDMAC0(DMA_CHAN)), c->frames);
    for (unsigned i=0;i<c->nbuf;++i) {
        volatile fbpt_entry *e=slot_entries(c,i);
        fprintf(stderr,"cio2[%s] slot=%u ctrl=%08x frame=%u line=%u bytes=%u\n",when,
                i,e[0].first.ctrl,e[0].first.frame_num,e[0].first.cur_line_num,e[1].second.num_of_bytes);
    }
}

static int inspect_burst(oc_cio2 *c, oc_cio2_frame *f)
{
    int ready = -1;
#ifdef ORCHARD_SCENE_WARMUP
    /* One-shot ring: only distinct, complete, software-owned slots count.
     * Recount from zero on every poll; no slot is ever rearmed here. */
    unsigned skip = ORCHARD_SCENE_WARMUP;
    if (c->nbuf <= skip || c->nbuf > OC_CIO2_MAX_BUFS) return -1;
#endif
    for (unsigned i=0;i<c->nbuf;++i) {
        volatile fbpt_entry *e=slot_entries(c,i);
        uint32_t ctrl=e[0].first.ctrl;
        if (ctrl & FBPT_CTRL_VALID) continue;
        atomic_thread_fence(memory_order_acquire);
        uint32_t bytes=e[1].second.num_of_bytes;
        if (bytes>c->frame_bytes) return -1;
#ifdef ORCHARD_SCENE_WARMUP
        if (skip && bytes==c->frame_bytes) { --skip; continue; }
#endif
        if (ready<0 && bytes==c->frame_bytes) ready=(int)i;
    }
    if (ready<0) return 0;
    volatile fbpt_entry *e=slot_entries(c,(unsigned)ready);
    atomic_thread_fence(memory_order_acquire);
    *f=(oc_cio2_frame){.slot=(unsigned)ready,.buf=(unsigned)ready,.ctrl=e[0].first.ctrl,
        .bytes=e[1].second.num_of_bytes,.frame_num=e[0].first.frame_num,
        .t_us=oc_now_us(),.data=c->buf[ready].va};
    return 1;
}

int oc_cio2_wait_burst(oc_cio2 *c, oc_cio2_frame *f, unsigned timeout_ms)
{
#ifdef ORCHARD_NATIVE_FIELD
    if (c->segmented) return -1;
#endif
    uint64_t deadline=oc_now_us()+(uint64_t)timeout_ms*1000;
    do {
        int r=inspect_burst(c,f);
        if (r) { if (r>0) c->frames++; else c->errors++; return r; }
        uint32_t status=rd(c,CDMAC0(DMA_CHAN));
        if (status==UINT32_MAX || !(status & CDMAC0_DMA_EN)) return -1;
        oc_sleep_us(1000);
    } while (oc_now_us()<deadline);
    return 0;
}

#ifdef ORCHARD_VIDEO_BURST
// One-shot ring: once a slot is returned it stays CPU-owned. Never count
// an in-progress descriptor twice, even when the poll spans multiple frames.
static int inspect_video(oc_cio2 *c, oc_cio2_frame out[OCFrontCount], unsigned *used, uint64_t now)
{
    if (c->nbuf!=OC_CIO2_MAX_BUFS || *used>OCFrontCount || !now) return -1;
    unsigned skip=ORCHARD_SCENE_WARMUP;
    for (unsigned i=0;i<c->nbuf;++i) {
        volatile fbpt_entry *e=slot_entries(c,i);
        uint32_t ctrl=e[0].first.ctrl;
        if (ctrl & FBPT_CTRL_VALID) continue;
        atomic_thread_fence(memory_order_acquire);
        uint32_t bytes=e[1].second.num_of_bytes;
        if (bytes>c->frame_bytes) return -1;
        if (bytes!=c->frame_bytes) continue;
        if (skip) { --skip; continue; }
        if (*used==OCFrontCount || (*used && i<=out[*used-1].slot)) continue;
        // A timestamp belongs to one observation only. Wait for a fresh
        // observation if the scheduler missed several completions.
        if (*used && now<=out[*used-1].t_us) continue;
        out[(*used)++]=(oc_cio2_frame){.slot=i,.buf=i,.ctrl=ctrl,.bytes=bytes,
            .frame_num=e[0].first.frame_num,.t_us=now,.data=c->buf[i].va};
    }
    return *used==OCFrontCount;
}

int oc_cio2_wait_video(oc_cio2 *c, oc_cio2_frame out[OCFrontCount], unsigned timeout_ms)
{
#ifdef ORCHARD_NATIVE_FIELD
    if (c->segmented) return -1;
#endif
    unsigned used=0;
    uint64_t deadline=oc_now_us()+(uint64_t)timeout_ms*1000;
    do {
        int rc=inspect_video(c,out,&used,oc_now_us());
        if (rc) return rc;
        uint32_t status=rd(c,CDMAC0(DMA_CHAN));
        if (status==UINT32_MAX || !(status & CDMAC0_DMA_EN)) return -1;
        oc_sleep_us(1000);
    } while (oc_now_us()<deadline);
    return 0;
}
#endif

int oc_cio2_wait_frame(oc_cio2 *c, oc_cio2_frame *f, unsigned timeout_ms)
{
#ifdef ORCHARD_NATIVE_FIELD
    if (c->segmented) return -1;
#endif
    uint64_t deadline = oc_now_us() + (uint64_t)timeout_ms * 1000;
    for (;;) {
        volatile fbpt_entry *e = slot_entries(c, c->next_slot);
        uint32_t ctrl = e[0].first.ctrl;
        if (!(ctrl & FBPT_CTRL_VALID)) {
            atomic_thread_fence(memory_order_acquire);
            f->slot = c->next_slot;
            f->buf = c->next_slot;
            f->ctrl = ctrl;
            f->bytes = e[1].second.num_of_bytes;
            if (f->bytes != c->frame_bytes) {
                // Hardware can take ownership before it writes the end-of-frame count.
                if (f->bytes < c->frame_bytes && oc_now_us() < deadline) {
                    oc_sleep_us(1000);
                    continue;
                }
                fprintf(stderr,"cio2: incomplete payload %u, expected %zu\n", f->bytes,c->frame_bytes);
                c->errors++;
                return -1;
            }
            f->frame_num = e[0].first.frame_num;
            f->t_us = oc_now_us();
            f->data = c->buf[f->buf].va;
            c->frames++;
            return 1;
        }
        uint32_t c0 = rd(c, CDMAC0(DMA_CHAN));
        if (c0 == 0xFFFFFFFFu || !(c0 & CDMAC0_DMA_EN)) {
            c->errors++;
            return -1;
        }
        if (oc_now_us() > deadline)
            return 0;
        oc_sleep_us(1000);
    }
}

void oc_cio2_requeue(oc_cio2 *c, const oc_cio2_frame *f)
{
    arm_slot(c, f->slot);
    c->next_slot = (f->slot + 1) % c->nbuf;
}

#ifdef ORCHARD_VIDEO_LIVE
// A cleared valid bit alone is insufficient: the IPU can still be writing
// the count. A later completed slot can prove an empty startup slot is past.
int oc_cio2_live(oc_cio2 *c, oc_cio2_frame *f, unsigned *warmup, unsigned timeout_ms)
{
    if (!c || !c->running || !f || !warmup || *warmup>3 || c->nbuf!=8 ||
        c->next_slot>=8 || !timeout_ms || timeout_ms>600) return -1;
    const uint64_t deadline=oc_now_us()+timeout_ms*1000ull;
#ifdef ORCHARD_NATIVE_FIELD
    c->live_error=NULL;
#endif
    while (oc_now_us()<deadline) {
        const uint32_t status=rd(c,CDMAC0(DMA_CHAN));
#ifdef ORCHARD_NATIVE_FIELD
        if (status==UINT32_MAX || !(status&CDMAC0_DMA_EN)) {
            c->live_error="receiver disabled"; return -1;
        }
        if (status&CDMAC0_DMA_HALTED) {
            c->live_error="receiver halted"; return -1;
        }
#else
        if (status==UINT32_MAX || !(status&CDMAC0_DMA_EN) || (status&CDMAC0_DMA_HALTED))
            return -1;
#endif
        const unsigned i=c->next_slot;
        volatile fbpt_entry *e=slot_entries(c,i);
        volatile fbpt_entry *later=slot_entries(c,(i+1)%8);
        volatile fbpt_entry *last=slot_entries(c,(i+7)%8);
        if (!(e[0].first.ctrl&FBPT_CTRL_VALID)) {
            atomic_thread_fence(memory_order_acquire);
            uint32_t count=e[1].second.num_of_bytes;
#ifdef ORCHARD_NATIVE_FIELD
            if (count>c->frame_bytes) { c->live_error="oversized frame"; return -1; }
#else
            if (count>c->frame_bytes) return -1;
#endif
            bool ahead=!(later[0].first.ctrl&FBPT_CTRL_VALID);
            atomic_thread_fence(memory_order_acquire);
            ahead=ahead && later[1].second.num_of_bytes==c->frame_bytes;
            if (count==c->frame_bytes || ahead) {
                // Refuse a drained ring instead of racing a hardware restart.
#ifdef ORCHARD_NATIVE_FIELD
                if (!(last[0].first.ctrl&FBPT_CTRL_VALID)) {
                    c->live_error="stream ring drained"; return -1;
                }
                if (!*warmup && count!=c->frame_bytes) {
                    c->live_error="short frame after warmup"; return -1;
                }
#else
                if (!(last[0].first.ctrl&FBPT_CTRL_VALID) ||
                    (!*warmup && count!=c->frame_bytes)) return -1;
#endif
                *f=(oc_cio2_frame){.slot=i,.buf=i,.bytes=count,
                    .frame_num=e[0].first.frame_num,.t_us=oc_now_us(),.data=c->buf[i].va};
                if (!*warmup && !ahead) { c->frames++; return 1; }
                if (*warmup && count==c->frame_bytes) --*warmup;
                oc_cio2_requeue(c,f);
                continue;
            }
        }
        oc_sleep_us(1000);
    }
    return 0;
}
#endif

void oc_cio2_stop(oc_cio2 *c)
{
    if (!c->dev || !c->running)
        return;
    const uint32_t q = PIPE_BASE(c->port);
    wr(c, q + IRQCTRL_MASK, 0);
    wr(c, q + IRQCTRL_ENABLE, 0);
    wr(c, q + CSIRX_ENABLE, 0);
    wr(c, q + MIPIBE_ENABLE, 0);
    wr(c, CDMAC0(DMA_CHAN), 0);
    for (int i = 0; i < 500; i++) {
        if (rd(c, CDMAC0(DMA_CHAN)) & CDMAC0_DMA_HALTED)
            break;
        oc_sleep_us(4000);
    }
    for (unsigned p = 0; p < NUM_PORTS; p++) {
        wr(c, PXM_FRF_CFG(p), rd(c, PXM_FRF_CFG(p)) | PXM_FRF_CFG_ABORT);
        wr(c, PBM_FOPN_ABORT, rd(c, PBM_FOPN_ABORT) | (1u << (8 * p)));
    }
    bool halted = false;
    oc_stop_cio2(c->dev, &halted); /* kext re-checks every channel and drops bus mastering */
    if (!halted)
        fprintf(stderr, "cio2: kext could not confirm DMA halt; buffers will be kept until exit\n");
    c->running = false;
}

void oc_cio2_release(oc_cio2 *c)
{
    if (!c->dev)
        return;
    if (c->running)
        oc_cio2_stop(c);
    for (unsigned b = 0; b < OC_CIO2_MAX_BUFS; b++) {
        for (unsigned l = 0; l < OC_CIO2_MAX_LOPS; l++)
            oc_dma_free(c->dev, &c->lop[b][l]);
        oc_dma_free(c->dev, &c->buf[b]);
#ifdef ORCHARD_NATIVE_FIELD
        if (c->segmented) for (unsigned part=1;part<OCFullParts;++part)
            oc_dma_free(c->dev,&c->tail[b][part-1]);
#endif
    }
    oc_dma_free(c->dev, &c->dummy_lop);
    oc_dma_free(c->dev, &c->dummy_page);
    oc_dma_free(c->dev, &c->fbpt);
}
