/* In-memory receiver and Y10 tests only. No sensor, illumination or IOKit. */
#include "camera_receiver_fake.h"
#include "oc_isp.h"
#include "oc_ir_timing.h"
#include "InfraredBars.h"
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

static void pattern(void) {
    oc_dev device={0};
    device.reg[kOCRegionCIO2]=regs;
    failAt=UINT_MAX;
    memset(regs,0,sizeof(regs));
    oc_cio2 ring;
    assert(!oc_ir_prepare(&ring,&device));
    assert(!oc_cio2_start(&ring) && master);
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
    assert(!master && oc_ir_bars(&ring,&frame));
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
