/*
 * Sunrise Point-LP pad control for the Surface Book 2 camera pins.
 *
 * Pin numbers come from the INT3472 (SKC1) _CRS/_DSM in the DSDT:
 *   0x54 = GPP_D12  clock enable    active high
 *   0x4D = GPP_D5   sensor reset    released when high
 *   0x16 = GPP_A22  privacy LED     active high
 * ACPI pin = group * 24 + index (GNUM in the DSDT); group register layout
 * comes from GPCL: {community, pins, padcfg, hostsw_own, pad_own, ...}.
 */
#ifndef OC_GPIO_H
#define OC_GPIO_H

#include "oc_hw.h"

typedef struct oc_pad {
    const char *name;
    unsigned region;      /* community mapping */
    uint32_t padcfg;      /* DW0 offset */
    uint32_t padown;      /* PAD_OWN register offset */
    uint32_t padown_shift;
    uint32_t lock;        /* PADCFGLOCK offset (LOCKTX at +4) */
    uint32_t bit;         /* pad bit within its group */
} oc_pad;

extern const oc_pad OC_PAD_CLK_EN;   /* GPP_D12 */
extern const oc_pad OC_PAD_RESET;    /* GPP_D5  */
extern const oc_pad OC_PAD_LED;      /* GPP_A22 */

#define OC_PADCFG0_TXSTATE  (1u << 0)
#define OC_PADCFG0_RXSTATE  (1u << 1)
#define OC_PADCFG0_TXDIS    (1u << 8)
#define OC_PADCFG0_RXDIS    (1u << 9)
#define OC_PADCFG0_PMODE    (7u << 10)

typedef struct oc_pad_state {
    uint32_t dw0, dw1;
    uint32_t owner;       /* 0 = host */
    bool cfg_locked, tx_locked;
} oc_pad_state;

int oc_pad_read(const oc_dev *d, const oc_pad *p, oc_pad_state *s);
/* Make the pad a host GPIO output and drive it. Refuses locked/foreign pads. */
int oc_pad_output(const oc_dev *d, const oc_pad *p, int level);
void oc_pad_print(const oc_dev *d, const oc_pad *p);

#endif
