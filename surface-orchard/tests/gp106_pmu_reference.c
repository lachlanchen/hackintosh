// SPDX-License-Identifier: GPL-2.0-only
// Compile the pinned nvgpu routines against a fixed in-memory recorder.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

typedef uint32_t u32;
#include "registers.h"

struct gk20a;
struct nvgpu_falcon {
    struct gk20a *g;
    u32 flcn_base;
    struct { int (*reset_eng)(struct gk20a *); } flcn_engine_dep_ops;
    struct { int (*reset)(struct nvgpu_falcon *); } flcn_ops;
};
struct nvgpu_pmu { struct gk20a *g; struct nvgpu_falcon *flcn; };
struct gk20a {
    struct nvgpu_pmu pmu;
    struct {
        struct {
            int (*reset_engine)(struct gk20a *,bool);
            bool (*is_engine_in_reset)(struct gk20a *);
            void (*pmu_enable_irq)(struct nvgpu_pmu *,bool);
        } pmu;
    } ops;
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
static void irq(struct nvgpu_pmu *p,bool on) { record(p->g,0,on ? 3 : 0); }
static void nvgpu_cg_slcg_pmu_load_enable(struct gk20a *g) { record(g,0,1); }
static void nvgpu_cg_blcg_pmu_load_enable(struct gk20a *g) { record(g,0,2); }
static int nvgpu_flcn_wait_idle(struct nvgpu_falcon *);
static int nvgpu_flcn_mem_scrub_wait(struct nvgpu_falcon *);

#define nvgpu_log_info(...) ((void)0)
#define nvgpu_log_fn(...) ((void)0)
#define nvgpu_err(...) assert(false)
#define nvgpu_warn(...) assert(false)
#include "pmu_steps.h"

// The model is idle on the first poll. Test deadlines separately.
static int nvgpu_flcn_wait_idle(struct nvgpu_falcon *f) {
    ++f->g->idles;
    return gk20a_is_falcon_idle(f) ? 0 : -EBUSY;
}
static int nvgpu_flcn_mem_scrub_wait(struct nvgpu_falcon *f) {
    ++f->g->scrubs;
    return gk20a_is_falcon_scrubbing_done(f) ? 0 : -ETIMEDOUT;
}

unsigned nvgpu_sequence(const u32 *steps,unsigned count,u32 *out,unsigned limit) {
    assert(count && !(count&1));
    struct gk20a g={.output=out,.limit=limit};
    struct nvgpu_falcon f={
        &g,pwr_falcon_imemc_r(0)-falcon_falcon_imemc_r(0),
        {nvgpu_pmu_reset},{gk20a_flcn_reset}
    };
    g.pmu.g=&g;
    g.pmu.flcn=&f;
    g.ops.pmu.reset_engine=gp106_pmu_engine_reset;
    g.ops.pmu.is_engine_in_reset=gp106_pmu_is_engine_in_reset;
    g.ops.pmu.pmu_enable_irq=irq;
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
    return g.used;
}
