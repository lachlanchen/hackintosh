// SPDX-License-Identifier: MIT
// Host adapters for the pinned encoder functions, never a PCI mapping.
#ifdef KERNEL
#error "Host reference only"
#endif
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "clc06f.h"

typedef uint32_t u32;
typedef uint64_t u64;
#ifdef PROFILE_RETRY
#include "hw_pbdma_gk20a.h"
#define do_div(n, d) ((n)/=(d))
#define fls(n) ((u32)(n) ? 32-__builtin_clz((u32)(n)) : 0)
#include "retry.h"
#else
u32 gk20a_fifo_pbdma_acquire_val(u64);
#if defined(PROFILE_GP106)
#include "hw_ccsr_gp106.h"
#include "hw_fifo_gp106.h"
#include "hw_ram_gp106.h"
#include "hw_pbdma_gp106.h"
#include "hw_gmmu_gp106.h"
#elif defined(PROFILE_shared)
#include "hw_ccsr_gm20b.h"
#include "hw_fifo_gk20a.h"
#include "hw_ram_gp10b.h"
#include "hw_pbdma_gp10b.h"
#include "hw_gmmu_gp10b.h"
#else
#error "Missing reference profile"
#endif

enum { GPU_LIT_GPFIFO_CLASS=1, NVGPU_SUPPORT_PLATFORM_ATOMIC=2, GMMU_PAGE_SIZE_SMALL=0,
       GMMU_PAGE_SIZE_BIG=1, gk20a_mem_flag_read_only=2 };
enum nvgpu_aperture { APERTURE_SYSMEM, APERTURE_SYSMEM_COH };
struct nvgpu_mem { u64 bus; u32 *words; };
struct fifo_runlist_info_gk20a { struct nvgpu_mem mem[1]; };
struct gk20a;
struct vm_gk20a;
struct gk20a {
    struct { struct nvgpu_mem userd; struct fifo_runlist_info_gk20a runlist_info[7]; } fifo;
    struct {
        struct { u32 (*get_pbdma_signature)(struct gk20a *); u32 (*pbdma_acquire_val)(u64); } fifo;
        struct {
            void (*init_pdb)(struct gk20a *, struct nvgpu_mem *, struct vm_gk20a *);
            void (*set_big_page_size)(struct gk20a *, struct nvgpu_mem *, u32);
        } mm;
        struct { u64 (*compression_page_size)(struct gk20a *); } fb;
        u32 (*get_litter_value)(struct gk20a *, int);
    } ops;
    u32 writes, reg[5], data[5];
};
struct channel_gk20a {
    struct gk20a *g;
    u64 userd_iova;
    struct nvgpu_mem inst_block;
    u32 chid;
    bool is_privileged_channel, bound;
};
struct tsg_gk20a { u32 tsgid, num_active_channels, timeslice_scale, timeslice_timeout; };
struct nvgpu_gmmu_pd { struct nvgpu_mem *mem; struct nvgpu_gmmu_pd *entries; };
struct gk20a_mmu_level { u32 entry_size; };
struct nvgpu_gmmu_attrs {
    enum nvgpu_aperture aperture;
    bool platform_atomic, valid, priv, cacheable;
    u32 pgsz, kind_v, rw_flag;
    u64 ctag;
};
struct vm_gk20a {
    struct gk20a *g;
    struct nvgpu_gmmu_pd pdb;
    u64 va_limit;
    u32 gmmu_page_sizes[2];
};
#define u64_lo32(x) ((u32)(x))
#define u64_hi32(x) ((u32)((x)>>32))
#define nvgpu_log_fn(g, ...) ((void)(g))
#define nvgpu_log_info(g, ...) ((void)(g))
#define nvgpu_smp_wmb() ((void)0)
#define nvgpu_atomic_set(out, value) (*(out)=(value))
#define gk20a_fifo_setup_ramfc_for_privileged_channel(c) abort()
#define NVGPU_FIFO_DEFAULT_TIMESLICE_SCALE (abort(),0u)
#define NVGPU_FIFO_DEFAULT_TIMESLICE_TIMEOUT (abort(),0u)
#define ilog2(v) (31u-__builtin_clz(v))
#define gk20a_from_vm(vm) ((vm)->g)
#define pte_dbg(g, attrs, ...) do { (void)(g); (void)(attrs); (void)virt_addr; } while (0)
#define pd_offset_from_index(l, i) ((l)->entry_size/4*(i))
#define pd_write(g, pd, offset, word) nvgpu_mem_wr32(g,(pd)->mem,offset,word)
#define nvgpu_inst_block_addr(g, mem) nvgpu_mem_get_addr(g,mem)

static bool nvgpu_is_enabled(struct gk20a *g, int option) {
    assert(g && option==NVGPU_SUPPORT_PLATFORM_ATOMIC);
    return false;
}
static u32 litter(struct gk20a *g, int what) {
    assert(g && what==GPU_LIT_GPFIFO_CLASS);
    return PASCAL_CHANNEL_GPFIFO_A;
}
static u64 compression(struct gk20a *g) { assert(g); return 65536; }
static u32 nvgpu_aperture_mask_raw(struct gk20a *g, enum nvgpu_aperture a, u32 nc, u32 coh, u32 vid) {
    assert(g && a==APERTURE_SYSMEM_COH && nc!=coh && vid!=coh);
    return coh;
}
static u32 nvgpu_aperture_mask(struct gk20a *g, struct nvgpu_mem *m, u32 nc, u32 coh, u32 vid) {
    assert(m && m->bus);
    return nvgpu_aperture_mask_raw(g,APERTURE_SYSMEM_COH,nc,coh,vid);
}
static u64 nvgpu_mem_get_addr(struct gk20a *g, struct nvgpu_mem *m) {
    assert(g && m && m->bus);
    return m->bus;
}
static void nvgpu_mem_wr32(struct gk20a *g, struct nvgpu_mem *m, u32 i, u32 word) {
    assert(g && m && m->words && i<1024);
    m->words[i]=word;
}
static void nvgpu_memset(struct gk20a *g, struct nvgpu_mem *m, u32 offset, int value, u32 n) {
    assert(g && m && m->words && !offset && !value && n==512);
    memset(m->words,value,n);
}
static void gk20a_writel(struct gk20a *g, u32 reg, u32 word) {
    assert(g->writes<5);
    g->reg[g->writes]=reg;
    g->data[g->writes++]=word;
}
static u32 gk20a_readl(struct gk20a *g, u32 reg) {
    assert(g->writes==1 && reg==0x800004);
    return 0;
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "operations.h"
#pragma clang diagnostic pop

bool channel_reference(u32 value,u32 enable,u32 disable,u32 reload) {
    assert(enable==ccsr_channel_enable_set_true_f() && disable==ccsr_channel_enable_clr_true_f() &&
           reload==ccsr_channel_force_ctx_reload_true_f());
    return ccsr_channel_enable_v(value)!=0;
}

// No reference function may submit work: register writes above only
// populate a five-word trace. All tables are indexed by known fixed VAs.
bool system_reference(const u64 *io, const u64 *pages, const uint8_t *instance,
                      const uint8_t *runlist, const uint8_t *tables, const u32 *trace) {
    struct gk20a g={0};
    g.ops.get_litter_value=litter;
    g.ops.fifo.get_pbdma_signature=gp10b_fifo_get_pbdma_signature;
    g.ops.fifo.pbdma_acquire_val=gk20a_fifo_pbdma_acquire_val;
    g.ops.mm.init_pdb=gp10b_mm_init_pdb;
    g.ops.fb.compression_page_size=compression;
    g.fifo.userd.bus=pages[1];
    g.fifo.runlist_info[3].mem[0].bus=pages[2];
    u32 ram[1024]={0}, list[4]={0};
    struct channel_gk20a ch={.g=&g, .userd_iova=pages[1], .inst_block={pages[0],ram}};
    struct tsg_gk20a tsg={0,1,3,128};
    u32 directory[5][1024]={{0}};
    struct nvgpu_mem memory[5];
    for (unsigned i=0;i<5;++i) memory[i]=(struct nvgpu_mem){io[4+i],directory[i]};
    struct vm_gk20a vm={&g,{memory,NULL},1ull<<40,{4096,65536}};
    gk20a_init_inst_block(&ch.inst_block,&vm,0);
    assert(!channel_gp10b_setup_ramfc(&ch,0x6123407000ull,256,0,0));
    assert(ram[ram_fc_acquire_w()]==(pbdma_acquire_retry_man_2_f()|pbdma_acquire_retry_exp_2_f()));
    gk20a_get_tsg_runlist_entry(&tsg,list);
    gk20a_get_ch_runlist_entry(&ch,list+2);
    channel_gm20b_bind(&ch);
    gk20a_fifo_runlist_hw_submit(&g,3,2,0);
    gk20a_fifo_runlist_hw_submit(&g,3,0,0);
    const u32 offsets[]={0x800000,0x800004,0x2270,0x2274,0x2274};
    assert(ch.bound && g.writes==5 && !memcmp(g.reg,offsets,sizeof(offsets)));
    struct nvgpu_gmmu_attrs attrs={.aperture=APERTURE_SYSMEM_COH, .valid=true};
    const u64 va=0x6123401000ull;
    const unsigned shifts[]={47,38,29,21};
    for (unsigned i=0;i<4;++i) {
        const u32 index=(va>>shifts[i])&(i==3?255:511);
        struct nvgpu_gmmu_pd entries[512]={{0}};
        entries[index].mem=&memory[i+1];
        struct nvgpu_gmmu_pd pd={&memory[i],entries};
        const struct gk20a_mmu_level level={i==3?16:8};
        const u64 bus=entries[index].mem->bus;
        if (i==3) update_gmmu_pde0_locked(&vm,&level,&pd,index,va,bus,&attrs);
        else update_gmmu_pde3_locked(&vm,&level,&pd,index,va,bus,&attrs);
    }
    for (unsigned i=0;i<4;++i) {
        attrs.rw_flag=(i==0 || i==3)?gk20a_mem_flag_read_only:0;
        __update_pte(&vm,directory[4]+2*(1+2*i),io[i],&attrs);
    }
    return !memcmp(instance,ram,sizeof(ram)) && !memcmp(runlist,list,sizeof(list)) &&
           !memcmp(trace,g.data,sizeof(g.data)) && !memcmp(tables,directory,sizeof(directory));
}
#endif
