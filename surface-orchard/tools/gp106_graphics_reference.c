// SPDX-License-Identifier: MIT
// Run pinned upstream controller routines on host memory only. No MMIO.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint32_t u32;
typedef uint64_t u64;
#include "hw_gr_gp106.h"

struct nvkm_device { u32 *out, count, result, instance, data; };
struct nvkm_falcon { struct nvkm_device *device; u32 base, cpu; };
struct gf100_gr {
    struct { struct { struct { struct nvkm_device *device; } subdev; } engine; } base;
    struct { struct nvkm_falcon falcon; } fecs, gpccs;
    u32 size, size_zcull, size_pm;
    bool firmware;
};
struct nvkm_gpuobj { u64 addr, pointer; };
struct nvkm_vma { u64 addr; };

static void nvkm_wr32(struct nvkm_device *d,u32 reg,u32 value) {
    assert(d->count<24);
    d->out[d->count*2]=reg;
    d->out[d->count++*2+1]=value;
    if (reg==gr_fecs_ctxsw_mailbox_r(0)) d->result=value;
    if (reg==gr_fecs_current_ctx_r()) d->instance=value;
    if (reg==gr_fecs_method_data_r()) d->data=value;
    if (reg!=gr_fecs_method_push_r()) return;
    if (value==gr_fecs_method_push_adr_set_watchdog_timeout_f()) assert(d->data==0x7fffffff);
    else if (value==gr_fecs_method_push_adr_discover_image_size_v()) d->result=0x10000;
    else if (value==gr_fecs_method_push_adr_discover_zcull_image_size_v()) d->result=0x3000;
    else if (value==gr_fecs_method_push_adr_discover_pm_image_size_v()) d->result=0x2800;
    else if (value==gr_fecs_method_push_adr_bind_pointer_v()) {
        assert(d->data==(gr_fecs_current_ctx_valid_f(1) | gr_fecs_current_ctx_ptr_f(d->data) |
                         gr_fecs_current_ctx_target_vid_mem_f()));
        d->result|=0x10;
        d->instance=d->data;
    } else {
        assert(value==gr_fecs_method_push_adr_wfi_golden_save_v() && d->instance==d->data);
        d->result|=1;
    }
}
static u32 nvkm_rd32(struct nvkm_device *d,u32 reg) {
    if (reg==gr_fecs_current_ctx_r()) return d->instance;
    assert(reg==gr_fecs_ctxsw_mailbox_r(0));
    return d->result;
}
static void nvkm_mask(struct nvkm_device *d,u32 reg,u32 bits,u32 word) {
    nvkm_wr32(d,reg,(nvkm_rd32(d,reg)&~bits)|word);
}
static u32 nvkm_falcon_rd32(struct nvkm_falcon *f,u32 reg) {
    assert(f->base+reg==gr_fecs_cpuctl_r() || f->base+reg==gr_gpccs_cpuctl_r());
    return f->cpu;
}
static void nvkm_falcon_wr32(struct nvkm_falcon *f,u32 reg,u32 value) {
    if (f->base==0x409000) {
        assert(f->base+reg==((f->cpu&64) ? gr_fecs_cpuctl_alias_r() : gr_fecs_cpuctl_r()));
        assert(value==gr_fecs_cpuctl_startcpu_f(1) && value==gr_fecs_cpuctl_alias_startcpu_f(1));
    } else assert(value==gr_gpccs_cpuctl_startcpu_f(1));
    nvkm_wr32(f->device,f->base+reg,value);
}
static void nvkm_wo32(struct nvkm_gpuobj *o,u32 address,u32 value) {
    assert(address==0x210 || address==0x214);
    o->pointer|=(u64)value<<((address-0x210)*8);
}
#define BIT(x) (1u<<(x))
#define lower_32_bits(x) ((u32)(x))
#define upper_32_bits(x) ((u32)((x)>>32))
#define nvkm_kmap(o) ((void)(o))
#define nvkm_done(o) ((void)(o))
#define nvkm_msec(d,t,...) do { assert((t)==2000); __VA_ARGS__ } while (0)
#define nvkm_falcon_start nvkm_falcon_v1_start
// The boot fixture links the same upstream function against a different device model.
static void nvkm_falcon_v1_start(struct nvkm_falcon *);
#include "graphics-ops.h"

void reference_graphics(u32 *words,u32 a,u32 b,u64 fb,u64 va,u64 pointer) {
    struct nvkm_device d={.out=words};
    struct gf100_gr g={.base.engine.subdev.device=&d,.firmware=true,
                       .fecs.falcon={&d,0x409000,a},.gpccs.falcon={&d,0x41a000,b}};
    struct nvkm_gpuobj inst={fb,0};
    struct nvkm_vma ctx={va};
    start_both(&g,&d);
    assert(d.count==5 && words[0]==gr_fecs_ctxsw_mailbox_r(0) &&
           words[2]==gr_gpccs_dmactl_r() && words[4]==gr_fecs_dmactl_r());
    assert((gr_fecs_dmactl_dmem_scrubbing_m()|gr_fecs_dmactl_imem_scrubbing_m())==6 &&
           (gr_gpccs_dmactl_dmem_scrubbing_m()|gr_gpccs_dmactl_imem_scrubbing_m())==6);
    assert(!discover(&g) && g.size==0x10000 && g.size_zcull==0x3000 && g.size_pm==0x2800);
    assert(!capture(&g,&inst,&ctx) && inst.pointer==pointer);
    invalidate(&d);
    assert(d.count==24 && d.instance==(fb>>12));
}
