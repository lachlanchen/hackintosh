// SPDX-License-Identifier: MIT
// Stand-ins for power, logging and MMIO only. The checked nvgpu functions
// included below decide the register order, masks, retry and delay behavior.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

typedef uint32_t u32;
#include <hw_fb_gm20b.h>
#include <hw_flush_gk20a.h>

struct nvgpu_mem { uint64_t addr; };
struct nvgpu_timeout { unsigned remaining; };
struct mm_gk20a { bool l2_op_lock,tlb_lock; };
struct gk20a {
    bool power_on;
    struct mm_gk20a mm;
    struct {
        struct { u32 (*get_flush_retries)(struct gk20a *,int); } mm;
        struct { void (*dump_vpr_info)(struct gk20a *), (*dump_wpr_info)(struct gk20a *); } fb;
    } ops;
};
enum { NVGPU_FLUSH_FB, NVGPU_FLUSH_L2_INV, NVGPU_FLUSH_L2_FLUSH };
#define gk20a_busy_noresume(g) ((void)0)
#define gk20a_idle_nosuspend(g) ((void)0)
#define nvgpu_mem_get_addr(g,p) ((p)->addr)
#define u64_lo32(x) ((u32)(x))
#define nvgpu_aperture_mask(g,p,a,b,c) (a)
#define nvgpu_timeout_init(g,p,n,t) ((p)->remaining=(n))
#define nvgpu_timeout_expired(p) (--(p)->remaining == 0)
#define nvgpu_timeout_peek_expired(p) ((p)->remaining == 0)
#define nvgpu_timeout_expired_msg(p,...) nvgpu_timeout_expired(p)
#define nvgpu_log_info(...) ((void)0)
#define nvgpu_log_fn(...) ((void)0)
#define nvgpu_warn(...) assert(false)
#define trace_gk20a_mm_fb_flush(x) ((void)0)
#define trace_gk20a_mm_fb_flush_done(x) ((void)0)
#define trace_gk20a_mm_l2_flush(x) ((void)0)
#define trace_gk20a_mm_l2_flush_done(x) ((void)0)
#define trace_gk20a_mm_l2_invalidate(x) ((void)0)
#define trace_gk20a_mm_l2_invalidate_done(x) ((void)0)
#define trace_gk20a_mm_tlb_invalidate(x) ((void)0)
#define trace_gk20a_mm_tlb_invalidate_done(x) ((void)0)

static void nvgpu_mutex_acquire(bool *v) { assert(!*v); *v=true; }
static void nvgpu_mutex_release(bool *v) { assert(*v); *v=false; }
static unsigned remaining,cycles,used,cap;
static u32 *trace;
static void event(u32 k,u32 r,u32 v) {
    assert(used+3<=cap);
    trace[used++]=k;
    trace[used++]=r;
    trace[used++]=v;
}
static void nvgpu_udelay(u32 us) { event('p',0,us); }
static u32 gk20a_readl(struct gk20a *g,u32 r) {
    bool mmu=r==fb_mmu_ctrl_r();
    assert(mmu ? g->mm.tlb_lock : g->mm.l2_op_lock);
    u32 v=mmu ? 0x18000 : 0;
    if (remaining) {
        v=mmu ? 0 : 1+(remaining%3);
        --remaining;
    }
    event('r',r,v);
    return v;
}
static void gk20a_writel(struct gk20a *g,u32 r,u32 v) {
    assert(g->mm.tlb_lock || g->mm.l2_op_lock);
    event('w',r,v);
    remaining=cycles;
}

#include "reference.inc"

unsigned reference(uint64_t root,unsigned delay,u32 *out,unsigned capacity) {
    struct gk20a g={.power_on=true};
    struct nvgpu_mem m={.addr=root};
    trace=out;
    cap=capacity;
    used=0;
    cycles=delay;
    assert(!gk20a_mm_fb_flush(&g));
    gk20a_mm_l2_flush(&g,true);
    remaining=cycles;
    assert(!gm20b_fb_tlb_invalidate(&g,&m));
    assert(!g.mm.tlb_lock && !g.mm.l2_op_lock);
    return used;
}
