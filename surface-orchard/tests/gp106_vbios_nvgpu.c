// Synthetic host fixture. No PCI access, device initialization or uploads.
#include <stdbool.h>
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
#define nvgpu_err(...) ((void)0)

struct gk20a;
struct nvgpu_falcon { struct gk20a *g; u32 flcn_base; };
struct nvgpu_bios_ucode {
    u8 *bootloader, *ucode, *dmem;
    u32 code_entry_point, bootloader_phys_base, bootloader_size;
    u32 phys_base, size, dmem_phys_base, dmem_size;
};
struct gk20a {
    struct {
        u8 *data, *devinit_tables, *bootscripts;
        struct nvgpu_bios_ucode devinit, preos;
        u32 devinit_tables_phys_base, devinit_script_phys_base;
        u32 devinit_tables_size, bootscripts_size;
        u32 size, expansion_rom_offset, vbios_version, vbios_oem_version;
        u32 condition_table_ptr, nvlink_config_data_offset, mem_strap_data_count, mem_strap_xlat_tbl_ptr;
        struct bit_token *perf_token, *clock_token, *virt_token;
    } bios;
    struct { struct nvgpu_falcon *flcn; } pmu;
    struct {
        struct {
            void (*preos_reload_check)(struct gk20a *);
            int (*preos_wait_for_halt)(struct gk20a *);
        } bios;
    } ops;
    u32 *words, count, capacity;
    unsigned polls, busy, starts;
};
#include "nvgpu.h"
_Static_assert(sizeof(struct falcon_ucode_desc_v1) == 48, "descriptor v1");
_Static_assert(sizeof(struct bit_token) == 6, "BIT token");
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
    struct gk20a g = { .bios.data = (u8 *)data };
    assert(!nvgpu_bios_parse_falcon_ucode_desc(&g, &g.bios.devinit, devinit));
    describe(data, &g.bios.devinit, out);
    if (preos) {
        assert(!nvgpu_bios_parse_falcon_ucode_desc(&g, &g.bios.preos, preos));
        describe(data, &g.bios.preos, out + 9);
    }
    out[18] = g.bios.devinit_tables_phys_base;
    out[19] = g.bios.devinit_script_phys_base;
}

// Never pass untrusted or saved images to this reference. The upstream
// walk assumes accessible bytes at every pointer in the image.
uint64_t nvgpu_version(const u8 *data, u32 size) {
    _Static_assert(sizeof(struct biosdata)==22, "Unexpected NVIDIA BIOSDATA read size");
    struct gk20a g = { .bios.data = (u8 *)data, .bios.size = size };
    assert(!nvgpu_bios_parse_rom(&g));
    return ((uint64_t)g.bios.vbios_version << 8) | g.bios.vbios_oem_version;
}

void nvgpu_directory(const u8 *data, u32 size, u32 out[25]) {
    struct gk20a g = { .bios.data = (u8 *)data, .bios.size = size };
    assert(!nvgpu_bios_parse_rom(&g));
    if (g.bios.devinit.bootloader) describe(data, &g.bios.devinit, out);
    if (g.bios.preos.bootloader) describe(data, &g.bios.preos, out + 9);
    out[18] = g.bios.devinit_tables_phys_base;
    out[19] = g.bios.devinit_script_phys_base;
    out[20] = g.bios.expansion_rom_offset;
    assert(g.bios.devinit_tables && g.bios.bootscripts);
    out[21] = (u32)(g.bios.devinit_tables - data);
    out[22] = g.bios.devinit_tables_size;
    out[23] = (u32)(g.bios.bootscripts - data);
    out[24] = g.bios.bootscripts_size;
}

// Device operations terminate in a synthetic recorder, never a PCI client.
#include "registers.h"
enum { Reset, InstructionMode, Tag, Instruction, DataMode, Data, Vector, Poll, ClearHalt };
static void note(struct gk20a *g, u32 port, u32 value) {
    assert(g->capacity - g->count >= 2);
    g->words[g->count++] = port;
    g->words[g->count++] = value;
}
static void gk20a_writel(struct gk20a *g, u32 reg, u32 value) {
    u32 port;
    if (reg == pwr_falcon_imemc_r(0)) port = InstructionMode;
    else if (reg == pwr_falcon_imemt_r(0)) port = Tag;
    else if (reg == pwr_falcon_imemd_r(0)) port = Instruction;
    else if (reg == pwr_falcon_dmemc_r(0)) port = DataMode;
    else { assert(reg == pwr_falcon_dmemd_r(0)); port = Data; }
    note(g, port, value);
}
static u32 gk20a_readl(struct gk20a *g, u32 reg) {
    assert(g->starts == 1);
    if (reg == pwr_falcon_cpuctl_r()) {
        ++g->polls;
        note(g, Poll, 100);
        return g->polls <= g->busy ? 0 : 16;
    }
    assert(reg == top_scratch1_r() && g->polls > g->busy);
    return 2;
}
static int nvgpu_flcn_reset(struct nvgpu_falcon *f) {
    note(f->g, Reset, 0);
    return 0;
}
static void nvgpu_flcn_bootstrap(struct nvgpu_falcon *f, u32 vector) {
    ++f->g->starts;
    note(f->g, Vector, vector);
}
static int nvgpu_flcn_wait_for_halt(struct nvgpu_falcon *f, u32 ms) {
    assert(ms == 2000 && f->g->starts == 2);
    note(f->g, Poll, 100);
    return 0;
}
static void nvgpu_flcn_clear_halt_intr_status(struct nvgpu_falcon *f, u32 ms) {
    assert(ms == 2000);
    note(f->g, ClearHalt, 0);
}
struct nvgpu_timeout { u32 count; };
#define nvgpu_mutex_acquire(lock) ((void)0)
#define nvgpu_mutex_release(lock) ((void)0)
#define nvgpu_udelay(delay) assert((delay) == 100)
#define gk20a_get_gr_idle_timeout(g) 2000
#define nvgpu_timeout_init(g, timer, n, type) ((timer)->count = (n))
#define nvgpu_timeout_expired(timer) (--(timer)->count == 0)
#define nvgpu_timeout_peek_expired(timer) ((timer)->count == 0)
#define DIV_ROUND_UP(n, unit) (((n) + (unit) - 1) / (unit))
#define flcn_mem_overflow_check(f, dst, n, kind) ((dst) >= 65536 || (n) > 65536 - (dst))
#define nvgpu_flcn_copy_to_imem(...) assert(!gk20a_flcn_copy_to_imem(__VA_ARGS__))
#include "devinit.h"

u32 nvgpu_trace(const u8 *data, u32 init, u32 preos, u32 tables, u32 scripts,
                u32 nt, u32 ns, u32 busy, u32 *words, u32 capacity) {
    struct gk20a g = {
        .bios = {.data = (u8 *)data, .devinit_tables = (u8 *)data + tables, .devinit_tables_size = nt,
                 .bootscripts = (u8 *)data + scripts, .bootscripts_size = ns},
        .words = words, .capacity = capacity, .busy = busy
    };
    struct nvgpu_falcon f = {&g, pwr_falcon_imemc_r(0) - falcon_falcon_imemc_r(0)};
    g.pmu.flcn = &f;
    g.ops.bios.preos_wait_for_halt = gp106_bios_preos_wait_for_halt;
    assert(!nvgpu_bios_parse_falcon_ucode_desc(&g, &g.bios.devinit, init));
    assert(!gp106_bios_devinit(&g) && g.polls == busy + 1);
    if (preos) {
        assert(!nvgpu_bios_parse_falcon_ucode_desc(&g, &g.bios.preos, preos));
        assert(!gp106_bios_preos(&g));
    }
    return g.count;
}

u32 nvgpu_capacities(u32 v) {
    return pwr_falcon_hwcfg_imem_size_v(v) | (pwr_falcon_hwcfg_dmem_size_v(v) << 16);
}

void nvgpu_power_fields(u32 *out) {
    out[0] = pwr_falcon_engine_r();
    out[1] = pwr_falcon_dmactl_r();
    out[2] = pwr_falcon_idlestate_r();
    out[3] = pwr_falcon_cpuctl_r();
    out[4] = pwr_falcon_hwcfg_r();
    out[5] = pwr_falcon_engine_reset_true_f();
    out[6] = pwr_falcon_engine_reset_false_f();
    out[7] = pwr_falcon_dmactl_imem_scrubbing_m();
    out[8] = pwr_falcon_dmactl_dmem_scrubbing_m();
}
