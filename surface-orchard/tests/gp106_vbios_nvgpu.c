// Metadata-only host fixture. No PCI access, driver initialization or uploads.
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define __packed __attribute__((packed))
#define nvgpu_log_fn(...) ((void)0)
#define nvgpu_log_info(...) ((void)0)

struct nvgpu_bios_ucode {
    const u8 *bootloader, *ucode, *dmem;
    u32 code_entry_point, bootloader_phys_base, bootloader_size;
    u32 phys_base, size, dmem_phys_base, dmem_size;
};
struct gk20a {
    struct {
        const u8 *data;
        struct nvgpu_bios_ucode devinit, preos;
        u32 devinit_tables_phys_base, devinit_script_phys_base;
    } bios;
};
#include "nvgpu.h"
_Static_assert(sizeof(struct falcon_ucode_desc_v1) == 48, "descriptor v1");
_Static_assert(sizeof(struct devinit_engine_interface) == 56, "DEVINIT interface");

static void describe(const u8 *p, const struct nvgpu_bios_ucode *a, u32 *out) {
    out[0] = (u32)(a->bootloader - p); out[1] = a->bootloader_size;
    out[2] = (u32)(a->ucode - p); out[3] = a->size;
    out[4] = (u32)(a->dmem - p); out[5] = a->dmem_size;
    out[6] = a->code_entry_point;
    out[7] = a->bootloader_phys_base; out[8] = a->dmem_phys_base;
    assert(a->phys_base == a->bootloader_phys_base + a->bootloader_size);
}

// Physical offsets come from the fixture generator, not the reader being tested.
void nvgpu_reference(const u8 *data, u32 devinit, u32 preos, u32 out[20]) {
    struct gk20a g = { .bios.data = data };
    assert(!nvgpu_bios_parse_falcon_ucode_desc(&g, &g.bios.devinit, devinit));
    describe(data, &g.bios.devinit, out);
    if (preos) {
        assert(!nvgpu_bios_parse_falcon_ucode_desc(&g, &g.bios.preos, preos));
        describe(data, &g.bios.preos, out + 9);
    }
    out[18] = g.bios.devinit_tables_phys_base;
    out[19] = g.bios.devinit_script_phys_base;
}
