/* In-memory receiver and Y10 tests only. No sensor, illumination or IOKit. */
#include "camera_receiver_fake.h"
#include "oc_isp.h"
#include "oc_ir_timing.h"
#include "InfraredBars.h"
#include "InfraredReceiver.h"
#include <math.h>

static unsigned value(unsigned x, unsigned y) {
    return (x + y * OCIRWidth) % 1024;
}

static void gradient(uint8_t *raw) {
    // Start with nonzero padding in every 25-pixel group and the tail.
    memset(raw, 0xff, OCIRBytes);
    for (unsigned y = 0; y < OCIRHeight; ++y) {
        for (unsigned x = 0; x < OCIRWidth; ++x) {
            uint8_t *group = raw + y * OCIRStride + x / 25 * 32;
            for (unsigned bit = 0; bit < 10; ++bit) {
                unsigned n = x % 25 * 10 + bit;
                if (!(value(x, y) & (1u << bit)))
                    group[n / 8] &= (uint8_t)~(1u << (n % 8));
            }
        }
    }
}

static void decode(const oc_cio2_frame *frame) {
    const size_t stride = OCIRWidth * 4 + 17, capacity = stride * OCIRHeight;
    uint8_t *out = malloc(capacity);
    assert(out && frame->bytes == OCIRBytes);
    memset(out, 0xa5, capacity);
    const uint8_t *raw = frame->data;
    assert(!oc_isp_ov7251_bgra(NULL, OCIRBytes, out, capacity, stride));
    assert(!oc_isp_ov7251_bgra(raw, OCIRBytes - 1, out, capacity, stride));
    assert(!oc_isp_ov7251_bgra(raw, OCIRBytes + 1, out, capacity, stride));
    assert(!oc_isp_ov7251_bgra(raw, OCIRBytes, out, capacity - 1, stride));
    assert(!oc_isp_ov7251_bgra(raw, OCIRBytes, out, capacity, OCIRWidth * 4 - 1));
    assert(!oc_isp_ov7251_bgra(raw, OCIRBytes, out, SIZE_MAX, SIZE_MAX));
    assert(!oc_isp_ov7251_bgra(out + 1, OCIRBytes, out, capacity, stride));
    assert(!oc_isp_ov7251_bgra(out, OCIRBytes, out + 1, capacity, stride));
    for (size_t i = 0; i < capacity; ++i) assert(out[i] == 0xa5);
    assert(oc_isp_ov7251_bgra(raw, OCIRBytes, out, capacity, stride));
    for (unsigned y = 0; y < OCIRHeight; ++y) {
        const uint8_t *row = out + y * stride;
        for (unsigned x = 0; x < OCIRWidth; ++x) {
            uint8_t expected = (uint8_t)lround(value(x, y) * 255.0 / 1023.0);
            assert(row[x * 4] == expected && row[x * 4 + 1] == expected);
            assert(row[x * 4 + 2] == expected && row[x * 4 + 3] == 255);
        }
        for (size_t i = OCIRWidth * 4; i < stride; ++i) assert(row[i] == 0xa5);
    }
    free(out);
}

static void receiver(unsigned nominal, unsigned period, unsigned blank) {
    assert(!allocations && !master);
    failAt = UINT_MAX;
    memset(regs, 0, sizeof(regs));
    oc_ir_timing timing = {0};
    assert(oc_ir_timing_for_mode(19200000, 319200000, 1, nominal, &timing));
    assert(timing.frame_ns == period && timing.blank_lines == blank);
    assert(timing.frame_lines == blank + OCIRHeight && timing.max_exposure_lines + 20 == timing.frame_lines);
    assert(timing.line_clocks == 928 && timing.pixel_hz == 48000000);
    oc_dev device = {0};
    device.reg[kOCRegionCIO2] = regs;
    oc_cio2 ring;
    assert(!oc_cio2_setup(&ring, &device, 2, 1, timing.link_hz, OCIRWidth, OCIRHeight, 4));
    assert(ring.bpl == OCIRStride && ring.frame_bytes == OCIRBytes && ring.pages == 98);
    unsigned count = allocations;
    assert(!oc_cio2_start(&ring) && master);
    const unsigned q = PIPE_BASE(2);
    assert(regs[(q + CSIRX_ENABLE) / 4] && regs[(q + CSIRX_NOF_ENABLED_LANES) / 4] == 1);
    assert(regs[(q + CSIRX_DLY_CNT_SETTLE(0)) / 4] && !regs[(q + CSIRX_DLY_CNT_SETTLE(1)) / 4]);
    assert(!regs[CSIRX_ENABLE / 4] && !regs[(PIPE_BASE(1) + CSIRX_ENABLE) / 4]);
    for (unsigned i = 0; i < 4; ++i) {
        fbpt_entry *slot = slot_entries(&ring, i);
        slot[0].first.ctrl = 0;
        slot[1].second.num_of_bytes = OCIRBytes;
    }
    oc_cio2_frame frame = {0};
    fbpt_entry *last = slot_entries(&ring, 3);
    last[1].second.num_of_bytes = OCIRBytes - 1;
    assert(oc_cio2_wait_burst(&ring, &frame, 3) == 0);
    last[1].second.num_of_bytes = OCIRBytes + 1;
    assert(oc_cio2_wait_burst(&ring, &frame, 3) == -1);
    last[1].second.num_of_bytes = OCIRBytes;
    gradient(ring.buf[3].va);
    assert(oc_cio2_wait_burst(&ring, &frame, 3) == 1 && frame.slot == 3);
    oc_cio2_stop(&ring);
    assert(!master && !regs[(q + CSIRX_ENABLE) / 4]);
    decode(&frame);
    oc_cio2_release(&ring);
    assert(!allocations);
    for (failAt = 0; failAt < count; ++failAt) {
        assert(oc_cio2_setup(&ring, &device, 2, 1, timing.link_hz, OCIRWidth, OCIRHeight, 4) < 0);
        assert(!master && !allocations);
    }
    printf("IR model: %u ns, 307200 Y10 samples, %u allocation failures; no camera access.\n", period, count);
}

static void vertical_bars(uint8_t *raw, bool flip, bool phase) {
    memset(raw,0,OCIRBytes);
    for (unsigned y=0;y<OCIRHeight;++y) for (unsigned x=0;x<OCIRWidth;++x) {
        const unsigned col=flip ? 7-x/80 : x/80;
        const unsigned sample=phase ? 1023*((col>>((x&1)+(y&1)))&1u) : col*142;
        uint8_t *base=raw+y*OCIRStride+(x/25)*32;
        for (unsigned k=0;k<10;++k) {
            const unsigned bit=(x%25)*10+k;
            if (sample&(1u<<k)) base[bit/8]|=1u<<(bit%8);
        }
    }
}

static void descriptors(oc_cio2 *ring, const oc_cio2_frame *frame) {
    assert(oc_ir_table(ring,frame));
    assert(!oc_ir_buffer(NULL,0) && !oc_ir_buffer(ring,OCIRAllocations));
    unsigned faults=0;
#define REJECT(field,value) do { \
    __typeof__(field) saved=(field); \
    (field)=(value); \
    assert(!oc_ir_table(ring,frame)); \
    (field)=saved; ++faults; \
} while (0)
    REJECT(ring->dev->master,true);
    REJECT(ring->dev->quarantine,true);
    REJECT(ring->nbuf,OCIRSlots+1);
    REJECT(ring->frames,2);
    REJECT(ring->dummy_lop.va[4095],0xff);
    REJECT(ring->dummy_lop.pa[0],ring->dummy_page.pa[0]);
    REJECT(ring->buf[0].pa[97],ring->buf[0].pa[66]);
    REJECT(ring->buf[0].pa[97],ring->buf[5].pa[61]);
    REJECT(ring->buf[0].pa[97],1ull<<39);
    REJECT(ring->buf[0].pa[97],0x1001);
    REJECT(ring->buf[1].va,ring->buf[0].va+4096);
    REJECT(ring->lop[5][0].va,ring->fbpt.va);
    for (unsigned i=OCIRSlots;i<OC_CIO2_SLOTS;++i)
        REJECT(slot_entries(ring,i)[0].first.ctrl,FBPT_CTRL_VALID);
    for (unsigned i=0;i<OCIRSlots;++i) {
        fbpt_entry *d=slot_entries(ring,i);
        uint32_t *p=(uint32_t *)(void *)ring->lop[i][0].va;
        REJECT(ring->lop[i][0].valid,false);
        REJECT(ring->buf[i].bytes,OCIRBytes-1);
        REJECT(d[0].first.first_page_offset,4);
        REJECT(d[1].second.num_of_pages,97);
        REJECT(d[1].second.last_page_available_bytes,4095);
        for (unsigned j=0;j<OC_CIO2_MAX_LOPS;++j) REJECT(d[j].lop_page_addr,0);
        REJECT(p[0],p[1]);
        REJECT(p[97],p[98]);
        REJECT(p[98],p[97]);
        REJECT(p[1023],p[1]);
        REJECT(d[1].second.num_of_bytes,OCIRBytes+1);
        if (!frame) {
            REJECT(d[0].first.ctrl,FBPT_CTRL_VALID);
            REJECT(d[0].first.cur_line_num,1);
            REJECT(d[0].first.frame_num,1);
            REJECT(d[1].second.timestamp,1);
            REJECT(d[1].second.num_of_bytes,1);
        } else if (i<=frame->slot) {
            REJECT(d[0].first.ctrl,FBPT_CTRL_VALID);
            REJECT(d[1].second.num_of_bytes,OCIRBytes-1);
        }
    }
    if (frame) {
        fbpt_entry *picked=slot_entries(ring,frame->slot);
        REJECT(picked[0].first.frame_num,1);
        REJECT(picked[0].first.ctrl,FBPT_CTRL_IOC);
        // A partial startup slot moves the fourth complete frame one place.
        oc_cio2_frame next=*frame;
        next.slot=next.buf=4;
        next.data=ring->buf[4].va;
        fbpt_entry *later=slot_entries(ring,4),*first=slot_entries(ring,0);
        later[0].first.ctrl=0;
        later[1].second.num_of_bytes=OCIRBytes;
        assert(!oc_ir_table(ring,&next));
        first[1].second.num_of_bytes=OCIRBytes-1;
        assert(oc_ir_table(ring,&next) && !oc_ir_table(ring,frame));
        first[1].second.num_of_bytes=OCIRBytes;
        arm_slot(ring,4);
    }
#undef REJECT
    assert(oc_ir_table(ring,frame));
    printf("IR descriptors: %u %s faults rejected.\n",faults,frame?"post-stop":"pre-start");
}

static void channel_checks(oc_cio2 *ring, bool stopped) {
    oc_dev *d=ring->dev;
    const bool active=ring->running;
    assert(!active || !stopped);
    assert(oc_ir_channels(d,active) && !oc_ir_channels(d,!active));
    assert(oc_ir_receiving(ring)==active);
    const uint32_t table=regs[CDMABA(0)/4];
    unsigned faults=0;
#define REFUSE(field,value) do { \
    __typeof__(field) orig=(field); \
    (field)=(value); \
    const uint32_t expected=regs[CDMABA(0)/4]; \
    assert(!oc_ir_receiving(ring)); \
    if (stopped) assert(!oc_ir_detach_table(ring)); \
    else if (!active) assert(!oc_ir_channels(d,false)); \
    assert(regs[CDMABA(0)/4]==expected); \
    (field)=orig; ++faults; \
} while (0)
    REFUSE(d->regLen[0],65535);
    REFUSE(d->reg[0],NULL);
    REFUSE(d->quarantine,true);
    REFUSE(d->master,!active);
    for (unsigned i=0;i<20;++i) {
        REFUSE(regs[CDMAC0(i)/4],UINT32_MAX);
        REFUSE(regs[CDMAC0(i)/4],regs[CDMAC0(i)/4]^CDMAC0_DMA_EN);
    }
    for (unsigned i=0;i<4;++i) {
        const unsigned base=PIPE_BASE(i);
        REFUSE(regs[(base+CSIRX_ENABLE)/4],!(active && i==2));
        REFUSE(regs[(base+MIPIBE_ENABLE)/4],!(active && i==2));
    }
    if (active || stopped) {
        REFUSE(ring->fbpt.pa[0],0);
        REFUSE(ring->fbpt.pa[0],ring->fbpt.pa[0]+1);
        REFUSE(ring->fbpt.valid,false);
        REFUSE(regs[CDMABA(0)/4],table+1);
        REFUSE(regs[CDMABA(0)/4],UINT32_MAX);
    }
    if (active) {
        REFUSE(regs[(PIPE_BASE(2)+CSIRX_NOF_ENABLED_LANES)/4],2);
        REFUSE(regs[INT_EN/4],1);
        assert(!oc_ir_detach_table(ring) && regs[CDMABA(0)/4]==table);
    }
    if (stopped) {
        REFUSE(regs[CDMAC0(0)/4],0);
        assert(table && oc_ir_detach_table(ring) && !regs[CDMABA(0)/4]);
        assert(!oc_ir_detach_table(ring));
    }
#undef REFUSE
    printf("IR channel ownership: %u %s changes rejected.\n",faults,
           active ? "running" : stopped ? "post-stop" : "idle");
}

static void pattern(void) {
    oc_dev device={0};
    device.reg[kOCRegionCIO2]=regs;
    device.regLen[kOCRegionCIO2]=sizeof(regs);
    failAt=UINT_MAX;
    memset(regs,0,sizeof(regs));
    oc_cio2 ring;
    assert(!oc_ir_prepare(&ring,&device));
    descriptors(&ring,NULL);
    channel_checks(&ring,false);
    assert(!oc_cio2_start(&ring) && master);
    channel_checks(&ring,false);
    for (unsigned i=0;i<4;++i) {
        fbpt_entry *slot=slot_entries(&ring,i);
        slot[0].first.ctrl=0;
        slot[1].second.num_of_bytes=OCIRBytes;
    }
    oc_cio2_frame frame={0};
    assert(oc_cio2_wait_burst(&ring,&frame,4)==1 && frame.slot==3);
    uint8_t *raw=ring.buf[3].va;
    vertical_bars(raw,false,false);
    assert(!oc_ir_bars(&ring,&frame));
    oc_cio2_stop(&ring);
    channel_checks(&ring,true);
    assert(!master && oc_ir_bars(&ring,&frame));
    descriptors(&ring,&frame);
    for (unsigned i=0;i<4;++i) {
        vertical_bars(raw,i&1,i&2);
        assert(oc_ir_bars(&ring,&frame));
        raw[OCIRStride*229+32+1]^=2;
        assert(!oc_ir_bars(&ring,&frame));
    }
    vertical_bars(raw,false,false);
    for (unsigned i=0;i<OCIRBytes;++i) {
        frame.bytes=i;
        assert(!oc_ir_bars(&ring,&frame));
    }
    frame.bytes=OCIRBytes;
    frame.ctrl=1;
    assert(!oc_ir_bars(&ring,&frame));
    frame.ctrl=0;
    ring.buf[3].pages--;
    assert(!oc_ir_bars(&ring,&frame));
    ring.buf[3].pages++;
    ++ring.errors;
    assert(!oc_ir_bars(&ring,&frame));
    ring.errors=0;
    gradient(raw);
    assert(!oc_ir_bars(&ring,&frame));
    memset(raw,0,OCIRBytes);
    assert(!oc_ir_bars(&ring,&frame));
    memset(raw,255,OCIRBytes);
    assert(!oc_ir_bars(&ring,&frame));
    oc_cio2_release(&ring);
    assert(!allocations);
    puts("IR bars: four synthetic patterns, corrupt frames and every truncation. No device I/O.");
}

int main(void) {
    oc_ir_timing timing = {.frame_ns = 777};
    assert(!oc_ir_timing_for_mode(19200000, 319200000, 1, 30, NULL));
    assert(!oc_ir_timing_for_mode(24000000, 319200000, 1, 30, &timing));
    assert(!oc_ir_timing_for_mode(19200000, 240000000, 1, 30, &timing));
    assert(!oc_ir_timing_for_mode(19200000, 319200000, 2, 30, &timing));
    assert(!oc_ir_timing_for_mode(19200000, 319200000, 1, 24, &timing));
    assert(timing.frame_ns == 777);
    receiver(30, 33330667, 1244);
    receiver(60, 16626667, 380);
    receiver(90, 11058667, 92);
    pattern();
}
