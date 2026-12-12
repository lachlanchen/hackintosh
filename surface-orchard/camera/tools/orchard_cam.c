/*
 * orchard-cam: bring-up and diagnostics for the Surface Book 2 front camera.
 *
 *   sudo orchard-cam info                 registers, pads, I2C controller (read only)
 *   sudo orchard-cam probe                power the OV5693, read its chip id, power off
 *   sudo orchard-cam capture [options]    stream N frames and save the last one
 *        --frames N     frames to capture (default 60)
 *        --full         2592x1944 instead of 1296x972 binned
 *        --bars         sensor colour-bar test pattern
 *        --order X      bggr|gbrg|grbg|rggb (default bggr)
 *        --out PREFIX   output prefix (default ./orchard-capture)
 *        --noflip       keep the sensor's native orientation
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "oc_cio2.h"
#include "oc_gpio.h"
#include "oc_hw.h"
#include "oc_i2c.h"
#include "oc_isp.h"
#include "oc_ov5693.h"

static volatile sig_atomic_t g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static const char *region_name[kOCRegionCount] = { "CIO2", "I2C2", "I2C3", "GPIO com0", "GPIO com1", "GPIO com3" };

static int cmd_info(oc_dev *d)
{
    printf("Regions:\n");
    for (unsigned r = 0; r < kOCRegionCount; r++)
        printf("  %-10s phys=%#llx len=%#llx %s\n", region_name[r], d->regPhys[r], d->regLen[r],
               d->reg[r] ? "mapped" : "missing");
    oc_cio2_print_pci(d);
    printf("Camera pads:\n");
    oc_pad_print(d, &OC_PAD_CLK_EN);
    oc_pad_print(d, &OC_PAD_RESET);
    oc_pad_print(d, &OC_PAD_LED);
    oc_i2c bus;
    if (!oc_i2c_init(&bus, d, kOCRegionI2C2, OV5693_I2C_ADDR))
        oc_i2c_print(&bus);
    return 0;
}

static int cmd_probe(oc_dev *d)
{
    oc_ov5693 s = { 0 };
    if (oc_ov5693_power_on(&s, d)) {
        fprintf(stderr, "probe: power-on failed\n");
        return 1;
    }
    printf("powered: ");
    oc_pad_print(d, &OC_PAD_CLK_EN);
    uint16_t id = 0;
    int r = oc_ov5693_detect(&s, &id);
    printf("OV5693 chip id: %04x %s\n", id, r == 0 ? "(match)" : "(NO MATCH)");
    oc_ov5693_power_off(&s);
    return r ? 1 : 0;
}

static int write_ppm(const char *path, const uint8_t *bgra, unsigned w, unsigned h, size_t stride)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    fprintf(f, "P6\n%u %u\n255\n", w, h);
    uint8_t *row = malloc((size_t)w * 3);
    for (unsigned y = 0; y < h; y++) {
        const uint8_t *s = bgra + (size_t)y * stride;
        for (unsigned x = 0; x < w; x++) {
            row[x * 3] = s[x * 4 + 2];
            row[x * 3 + 1] = s[x * 4 + 1];
            row[x * 3 + 2] = s[x * 4];
        }
        fwrite(row, 1, (size_t)w * 3, f);
    }
    free(row);
    fclose(f);
    return 0;
}

static oc_bayer parse_order(const char *s)
{
    if (!strcmp(s, "gbrg")) return OC_BAYER_GBRG;
    if (!strcmp(s, "grbg")) return OC_BAYER_GRBG;
    if (!strcmp(s, "rggb")) return OC_BAYER_RGGB;
    return OC_BAYER_BGGR;
}

static int cmd_capture(oc_dev *d, int argc, char **argv)
{
    unsigned frames = 60;
    bool full = false, bars = false, flip = true;
    const char *prefix = "orchard-capture";
    oc_isp_params isp;
    oc_isp_defaults(&isp);
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--full")) full = true;
        else if (!strcmp(argv[i], "--bars")) bars = true;
        else if (!strcmp(argv[i], "--noflip")) flip = false;
        else if (!strcmp(argv[i], "--order") && i + 1 < argc) isp.order = parse_order(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) prefix = argv[++i];
        else { fprintf(stderr, "capture: unknown option %s\n", argv[i]); return 2; }
    }

    oc_ov5693 s = { 0 };
    oc_cio2 c;
    oc_ov5693_mode m;
    oc_ov5693_mode_default(&m, !full);
    m.hflip = m.vflip = flip;
    m.test_pattern = bars ? 2 : 0;
    int rc = 1;

    if (oc_cio2_power_up(d))
        return 1;
    if (oc_ov5693_power_on(&s, d))
        return 1;
    uint16_t id = 0;
    if (oc_ov5693_detect(&s, &id)) {
        fprintf(stderr, "capture: sensor id %04x, expected 5690\n", id);
        goto off;
    }
    if (oc_ov5693_configure(&s, &m)) {
        fprintf(stderr, "capture: sensor configuration failed\n");
        goto off;
    }
    if (oc_cio2_setup(&c, d, OV5693_CSI_PORT, OV5693_LANES, OV5693_LINK_FREQ, m.width, m.height, 6))
        goto off;
    printf("mode %ux%u bpl %u frame %zu bytes, %u pages, vts %u\n", m.width, m.height, c.bpl, c.frame_bytes,
           c.pages, m.vts);
    if (oc_cio2_start(&c))
        goto release;
    if (oc_ov5693_stream(&s, true)) {
        fprintf(stderr, "capture: stream on failed\n");
        goto release;
    }
    oc_sleep_us(50000);
    oc_cio2_dump(&c, "after stream-on");

    uint8_t *last = malloc(c.frame_bytes);
    unsigned got = 0, timeouts = 0;
    uint64_t t0 = oc_now_us();
    double exposure = s.exposure * (double)s.again / 128.0; /* lines at 1x */
    while (got < frames && !g_stop) {
        oc_cio2_frame f;
        int r = oc_cio2_wait_frame(&c, &f, 500);
        if (r < 0) {
            oc_cio2_dump(&c, "dma error");
            break;
        }
        if (r == 0) {
            oc_cio2_dump(&c, "timeout");
            if (++timeouts >= 4)
                break;
            continue;
        }
        memcpy(last, f.data, c.frame_bytes);
        oc_cio2_requeue(&c, &f);
        got++;
        oc_isp_stats st;
        oc_isp_stats_raw(last, c.bpl, c.width, c.height, &isp, &st);
        if (!bars) {
            oc_isp_awb(&isp, &st, 0.3f);
            /* Auto exposure toward mean luma 0.18 (linear), exposure first, then gain. */
            double target = 0.18, cur = st.mean_luma < 0.002 ? 0.002 : st.mean_luma;
            double ratio = target / cur;
            if (ratio > 4) ratio = 4;
            if (ratio < 0.25) ratio = 0.25;
            if (ratio < 0.92 || ratio > 1.08) {
                exposure *= 1.0 + 0.6 * (ratio - 1.0);
                unsigned maxe = oc_ov5693_max_exposure(&s);
                unsigned lines = exposure > maxe ? maxe : (unsigned)(exposure < 1 ? 1 : exposure);
                unsigned gain = (unsigned)(exposure / lines * 128.0);
                oc_ov5693_set_exposure(&s, lines, gain);
            }
        }
        if (got <= 3 || got % 10 == 0)
            printf("frame %3u slot %2u ctrl %08x bytes %u num %u luma %.3f rgb %.3f/%.3f/%.3f wb %.2f/%.2f exp %u gain %#x\n",
                   got, f.slot, f.ctrl, f.bytes, f.frame_num, st.mean_luma, st.mean_r, st.mean_g, st.mean_b,
                   isp.wb_r, isp.wb_b, s.exposure, s.again);
    }
    double secs = (oc_now_us() - t0) / 1e6;
    printf("captured %u frames in %.2f s (%.1f fps)\n", got, secs, got / (secs > 0 ? secs : 1));
    oc_cio2_dump(&c, "end");
    oc_ov5693_stream(&s, false);
    oc_cio2_stop(&c);

    if (got) {
        char path[1024];
        snprintf(path, sizeof(path), "%s.raw", prefix);
        FILE *f = fopen(path, "wb");
        if (f) {
            fwrite(last, 1, c.frame_bytes, f);
            fclose(f);
        }
        unsigned qw = c.width / 2, qh = c.height / 2;
        uint8_t *img = malloc((size_t)qw * qh * 4);
        if (!oc_isp_quad_bgra(last, c.bpl, c.width, c.height, &isp, img, (size_t)qw * 4)) {
            fprintf(stderr, "could not convert quad image\n");
            free(img);
            free(last);
            goto release;
        }
        snprintf(path, sizeof(path), "%s-quad.ppm", prefix);
        write_ppm(path, img, qw, qh, (size_t)qw * 4);
        free(img);
        unsigned bw = c.width - 4, bh = c.height - 4;
        img = malloc((size_t)bw * bh * 4);
        if (!oc_isp_bilinear_bgra(last, c.bpl, c.width, c.height, &isp, 2, 2, bw, bh, img, (size_t)bw * 4)) {
            free(img);
            fprintf(stderr,"Demosaic failed\n");
            free(last);
            goto release;
        }
        snprintf(path, sizeof(path), "%s-full.ppm", prefix);
        write_ppm(path, img, bw, bh, (size_t)bw * 4);
        free(img);
        printf("saved %s.raw, %s-quad.ppm, %s-full.ppm\n", prefix, prefix, prefix);
        rc = 0;
    }
    free(last);
release:
    oc_cio2_release(&c);
off:
    oc_ov5693_power_off(&s);
    return rc;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: orchard-cam info|probe|capture [options]\n");
        return 2;
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    oc_dev d;
    if (oc_open(&d))
        return 1;
    int rc;
    if (!strcmp(argv[1], "info"))
        rc = cmd_info(&d);
    else if (!strcmp(argv[1], "probe"))
        rc = cmd_probe(&d);
    else if (!strcmp(argv[1], "capture"))
        rc = cmd_capture(&d, argc - 2, argv + 2);
    else {
        fprintf(stderr, "unknown command %s\n", argv[1]);
        rc = 2;
    }
    oc_close(&d);
    return rc;
}
