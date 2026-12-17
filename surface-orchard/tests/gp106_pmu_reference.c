// SPDX-License-Identifier: GPL-2.0-only
// Compile the pinned nvgpu routines against a fixed in-memory recorder.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint32_t u32;
#include "registers.h"

struct gk20a;
struct nvgpu_falcon;
struct nvgpu_falcon_ops {
    int (*reset)(struct nvgpu_falcon *);
    void (*set_irq)(struct nvgpu_falcon *,bool);
};
struct nvgpu_falcon {
    struct gk20a *g;
    u32 flcn_base;
    struct { int (*reset_eng)(struct gk20a *); } flcn_engine_dep_ops;
    struct nvgpu_falcon_ops flcn_ops;
    u32 intr_mask,intr_dest;
    bool is_interrupt_enabled;
};
struct nvgpu_pmu { struct gk20a *g; struct nvgpu_falcon *flcn; };
struct gk20a {
    struct nvgpu_pmu pmu;
    struct {
        struct {
            int (*reset_engine)(struct gk20a *,bool);
            bool (*is_engine_in_reset)(struct gk20a *);
            void (*pmu_enable_irq)(struct nvgpu_pmu *,bool);
            u32 (*get_irqdest)(struct gk20a *);
        } pmu;
        struct { void (*intr_unit_config)(struct gk20a *,bool,bool,u32); } mc;
        struct {
            void (*slcg_pmu_load_gating_prod)(struct gk20a *,bool);
            void (*blcg_pmu_load_gating_prod)(struct gk20a *,bool);
        } clock_gating;
    } ops;
    u32 mc_intr_mask_restore[2];
    bool cg_pg_lock,slcg_enabled,blcg_enabled;
    u32 *output,limit,used,engine,scrubs,idles;
};

static void record(struct gk20a *g,u32 reg,u32 value) {
    assert(g->limit-g->used>=2);
    g->output[g->used++]=reg;
    g->output[g->used++]=value;
}
static void gk20a_writel(struct gk20a *g,u32 reg,u32 value) {
    if (reg==pwr_falcon_engine_r()) g->engine=value;
    record(g,reg,value);
}
static u32 gk20a_readl(struct gk20a *g,u32 reg) {
    if (reg==pwr_falcon_engine_r()) return g->engine;
    assert(reg==pwr_falcon_idlestate_r() || reg==pwr_falcon_dmactl_r() ||
           reg==g->pmu.flcn->flcn_base+4 || reg==g->pmu.flcn->flcn_base+8);
    return 0;
}
struct gating_desc { u32 addr,prod,disable; };
#define GATING_DESC_SIZE ((u32)sizeof(struct gating_desc))
#define gk20a_from_pmu(pmu) ((pmu)->g)
enum { NVGPU_GPU_CAN_SLCG, NVGPU_GPU_CAN_BLCG };
static bool nvgpu_is_enabled(struct gk20a *g,unsigned key) {
    assert(g && (key==NVGPU_GPU_CAN_BLCG || key==NVGPU_GPU_CAN_SLCG));
    return true;
}
static void nvgpu_mutex_acquire(bool *p) { assert(!*p); *p=true; }
static void nvgpu_mutex_release(bool *p) { assert(*p); *p=false; }
static int nvgpu_flcn_wait_idle(struct nvgpu_falcon *);
static int nvgpu_flcn_mem_scrub_wait(struct nvgpu_falcon *);

#define nvgpu_log_info(...) ((void)0)
#define nvgpu_log_fn(...) ((void)0)
#define nvgpu_err(...) assert(false)
#define nvgpu_warn(...) assert(false)
#pragma clang diagnostic push
// Pinned get_irqdest has a mandatory but unused controller argument.
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "pmu_steps.h"
#pragma clang diagnostic pop

// The model is idle on the first poll. Test deadlines separately.
static int nvgpu_flcn_wait_idle(struct nvgpu_falcon *f) {
    ++f->g->idles;
    return gk20a_is_falcon_idle(f) ? 0 : -EBUSY;
}
static int nvgpu_flcn_mem_scrub_wait(struct nvgpu_falcon *f) {
    ++f->g->scrubs;
    return gk20a_is_falcon_scrubbing_done(f) ? 0 : -ETIMEDOUT;
}

unsigned nvgpu_sequence(const u32 *steps,unsigned count,u32 *out,unsigned limit,unsigned clocks) {
    assert(mc_intr_en_r(NVGPU_MC_INTR_STALLING)==0x140 &&
           mc_intr_en_r(NVGPU_MC_INTR_NONSTALLING)==0x144);
    assert(pwr_falcon_exterrstat_r()==0x10a16c && pwr_falcon_exterrstat_valid_m()==0x80000000U);
    assert(pwr_falcon_irqstat_halt_true_f()==16 &&
           (pwr_falcon_irqmset_wdtmr_f(1)|pwr_falcon_irqstat_exterr_true_f()|
            pwr_falcon_irqstat_swgen0_true_f())==0x62);
    assert(count && !(count&1) && clocks<4);
    struct gk20a g={.output=out,.limit=limit,.mc_intr_mask_restore={0x12500001,0x0c500043},
                    .slcg_enabled=(clocks&1)!=0,.blcg_enabled=(clocks&2)!=0};
    struct nvgpu_falcon f={
        &g,pwr_falcon_imemc_r(0)-falcon_falcon_imemc_r(0),
        {nvgpu_pmu_reset},{gk20a_flcn_reset,gk20a_flcn_set_irq},0,0,true
    };
    g.pmu.g=&g;
    g.pmu.flcn=&f;
    g.ops.pmu.reset_engine=gp106_pmu_engine_reset;
    g.ops.pmu.is_engine_in_reset=gp106_pmu_is_engine_in_reset;
    g.ops.pmu.pmu_enable_irq=gk20a_pmu_enable_irq;
    g.ops.pmu.get_irqdest=gk20a_pmu_get_irqdest;
    g.ops.mc.intr_unit_config=mc_gp10b_intr_unit_config;
    g.ops.clock_gating.slcg_pmu_load_gating_prod=gp106_slcg_pmu_load_gating_prod;
    g.ops.clock_gating.blcg_pmu_load_gating_prod=gp106_blcg_pmu_load_gating_prod;
    unsigned resets=0;
    for (unsigned i=0;i<count;i+=2) {
        u32 v=steps[i+1];
        switch (steps[i]) {
        case 0: ++resets; assert(!nvgpu_flcn_reset(&f)); break;
        case 1: gk20a_writel(&g,pwr_falcon_imemc_r(0),v); break;
        case 2: gk20a_writel(&g,pwr_falcon_imemt_r(0),v); break;
        case 3: gk20a_writel(&g,pwr_falcon_imemd_r(0),v); break;
        case 4: gk20a_writel(&g,pwr_falcon_dmemc_r(0),v); break;
        case 5: gk20a_writel(&g,pwr_falcon_dmemd_r(0),v); break;
        case 6: assert(!gk20a_falcon_bootstrap(&f,v)); break;
        case 7: assert(v==100); break;
        case 8: assert(gk20a_flcn_clear_halt_interrupt_status(&f)); break;
        default: assert(false);
        }
    }
    assert(resets && resets<=2 && g.idles==2*resets && g.scrubs==2*resets && !g.engine);
    assert(!g.cg_pg_lock && g.mc_intr_mask_restore[0]==0x13500001 &&
           g.mc_intr_mask_restore[1]==0x0c500043);
    return g.used;
}
