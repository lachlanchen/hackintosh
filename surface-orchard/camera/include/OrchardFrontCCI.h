#pragma once
#include "OrchardOV5693Table.h"

/* Only CAMF configuration used by the fixed front-camera modes. No bus/address input. */
static inline int oc_front_allowed(uint64_t op, uint64_t reg, uint64_t width, uint64_t v)
{
    if (op == 0) return reg == 0x300a && width == 2 && v == 0;
    if (op != 1 || !width || width > 3 || v >= (1ull << (8*width))) return 0;
    if (width == 1) {
        for (unsigned i = 0; i < sizeof(global_regs)/sizeof(global_regs[0]); ++i)
            if (reg == global_regs[i].reg && v == global_regs[i].val) return 1;
        switch (reg) {
        case 0x0100: return v < 2;
        case 0x0103: return v == 1;
        case 0x3208: return v == 0 || v == 0x10 || v == 0xa0;
        case 0x3814: case 0x3815: return v == 0x11 || v == 0x31;
        case 0x3820: return (v & ~0x43ull) == 0;
        case 0x3821: return (v & ~0x07ull) == 0x18;
        case 0x5e00: return v == 0 || v == 0x80;
        }
    }
    if (width == 2) return ((reg == 0x3400 || reg == 0x3402 || reg == 0x3404) && v == 1024)
        || (reg == 0x350a && v <= 0x3ff) || (!(reg&1) && reg >= 0x3800 && reg <= 0x3812);
    return width == 3 && reg == 0x3500 && !(v & ~0xffff0ull);
}
