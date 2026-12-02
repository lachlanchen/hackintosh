#include "oc_gpio.h"

#include <stdio.h>

/* Group D: community 1, padcfg 0x4C0, PAD_OWN base 0x30, LOCK reg_num 1 -> 0xA8. */
const oc_pad OC_PAD_CLK_EN = { "GPP_D12 clk-enable", kOCRegionGPIOCom1, 0x4C0 + 12 * 8, 0x30 + (12 / 8) * 4, (12 % 8) * 4, 0xA8, 12 };
const oc_pad OC_PAD_RESET  = { "GPP_D5 reset", kOCRegionGPIOCom1, 0x4C0 + 5 * 8, 0x30 + (5 / 8) * 4, (5 % 8) * 4, 0xA8, 5 };
/* Group A: community 0, padcfg 0x400, PAD_OWN base 0x20, LOCK reg_num 0 -> 0xA0. */
const oc_pad OC_PAD_LED    = { "GPP_A22 privacy-led", kOCRegionGPIOCom0, 0x400 + 22 * 8, 0x20 + (22 / 8) * 4, (22 % 8) * 4, 0xA0, 22 };

int oc_pad_read(const oc_dev *d, const oc_pad *p, oc_pad_state *s)
{
    if (!d->reg[p->region])
        return -1;
    s->dw0 = oc_rd(d, p->region, p->padcfg);
    s->dw1 = oc_rd(d, p->region, p->padcfg + 4);
    s->owner = (oc_rd(d, p->region, p->padown) >> p->padown_shift) & 0xf;
    s->cfg_locked = (oc_rd(d, p->region, p->lock) >> p->bit) & 1;
    s->tx_locked = (oc_rd(d, p->region, p->lock + 4) >> p->bit) & 1;
    if (s->dw0 == 0xFFFFFFFFu)
        return -1;
    return 0;
}

void oc_pad_print(const oc_dev *d, const oc_pad *p)
{
    oc_pad_state s;
    if (oc_pad_read(d, p, &s)) {
        printf("  %-22s unreadable\n", p->name);
        return;
    }
    printf("  %-22s DW0=%08x DW1=%08x mode=%u tx=%s rx=%s out=%u in=%u owner=%u lock=%u/%u\n",
           p->name, s.dw0, s.dw1, (s.dw0 >> 10) & 7,
           (s.dw0 & OC_PADCFG0_TXDIS) ? "off" : "on", (s.dw0 & OC_PADCFG0_RXDIS) ? "off" : "on",
           s.dw0 & 1, (s.dw0 >> 1) & 1, s.owner, s.cfg_locked, s.tx_locked);
}

int oc_pad_output(const oc_dev *d, const oc_pad *p, int level)
{
    oc_pad_state s;
    if (oc_pad_read(d, p, &s)) {
        fprintf(stderr, "gpio: %s unreadable\n", p->name);
        return -1;
    }
    if (s.owner != 0) {
        fprintf(stderr, "gpio: %s is owned by another agent (%u)\n", p->name, s.owner);
        return -1;
    }
    uint32_t v = s.dw0;
    bool need_cfg = (v & OC_PADCFG0_PMODE) || (v & OC_PADCFG0_TXDIS);
    if (need_cfg && s.cfg_locked) {
        fprintf(stderr, "gpio: %s is locked in a non-output configuration\n", p->name);
        return -1;
    }
    if (s.tx_locked && ((v & 1) != (uint32_t)(level & 1))) {
        fprintf(stderr, "gpio: %s output state is locked\n", p->name);
        return -1;
    }
    v &= ~(OC_PADCFG0_PMODE | OC_PADCFG0_TXDIS | OC_PADCFG0_TXSTATE);
    v |= level ? OC_PADCFG0_TXSTATE : 0;
    oc_wr(d, p->region, p->padcfg, v);
    uint32_t back = oc_rd(d, p->region, p->padcfg);
    if ((back & (OC_PADCFG0_PMODE | OC_PADCFG0_TXDIS | OC_PADCFG0_TXSTATE)) !=
        (v & (OC_PADCFG0_PMODE | OC_PADCFG0_TXDIS | OC_PADCFG0_TXSTATE))) {
        fprintf(stderr, "gpio: %s write did not stick (wrote %08x read %08x)\n", p->name, v, back);
        return -1;
    }
    return 0;
}
