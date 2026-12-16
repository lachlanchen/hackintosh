// SPDX-License-Identifier: MIT
// Pinned Linux v6.12 NVKM routines operate on bounded host buffers only.
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;
struct nvkm_gpuobj { uint8_t *memory; unsigned limit; };
struct gf100_gr_chan;
struct nvkm_object { struct gf100_gr_chan *channel; };
struct vma { u64 addr; };
struct gf100_gr;
struct gf100_grctx_func {
    void (*bundle)(struct gf100_gr_chan *,u64,u32);
    u32 bundle_size, bundle_min_gpm_fifo_depth, bundle_token_limit;
    void (*pagepool)(struct gf100_gr_chan *,u64);
    u32 pagepool_size;
    u32 (*attrib_cb_size)(struct gf100_gr *);
    void (*attrib_cb)(struct gf100_gr_chan *,u64,u32);
    void (*attrib)(struct gf100_gr_chan *);
    u32 attrib_nr_max, attrib_nr, alpha_nr_max, alpha_nr, gfxp_nr;
};
struct gf100_gr_func { int gpc_nr,tpc_nr,ppc_nr; const struct gf100_grctx_func *grctx; };
struct gf100_gr {
    const struct gf100_gr_func *func;
    int gpc_nr, tpc_total, ppc_tpc_max, ppc_mask[6], ppc_tpc_nr[6][3];
    int firmware, size;
    const u32 *data;
};
struct gf100_gr_chan {
    struct gf100_gr *gr;
    struct nvkm_gpuobj *mmio;
    u32 mmio_nr;
    struct vma *pagepool, *bundle_cb, *attrib_cb, *mmio_vma;
};

#define gf100_gr_chan(obj) ((obj)->channel)
#define min(a,b) ((a)<(b)?(a):(b))
#define unlikely(x) (x)
#define nvkm_wr32(...) abort()
#define nvkm_kmap(x) ((void)(x))
#define nvkm_done(x) ((void)(x))
#define nvkm_gpuobj_new(dev, size, align, zero, parent, dest) ((void)(align), *(dest)=(parent), 0)
#define lower_32_bits(x) ((u32)(x))
#define upper_32_bits(x) ((u32)((x)>>32))

static void nvkm_wo32(struct nvkm_gpuobj *m,u32 offset,u32 value) {
    assert(m && !(offset%4) && offset<=m->limit-4);
    memcpy(m->memory+offset,&value,4);
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "gr_operations.h"
#pragma clang diagnostic pop

enum nvkm_memory_target { NVKM_MEM_TARGET_VRAM, NVKM_MEM_TARGET_HOST, NVKM_MEM_TARGET_NCOH };
enum { NVKM_ENGINE_SW, NVKM_ENGINE_GR, NVKM_ENGINE_SEC, NVKM_ENGINE_MSPDEC, NVKM_ENGINE_MSPPP,
       NVKM_ENGINE_MSVLD, NVKM_ENGINE_VIC, NVKM_ENGINE_MSENC, NVKM_ENGINE_NVDEC, NVKM_ENGINE_NVENC };
struct nvkm_chan { struct nvkm_gpuobj *inst; };
struct nvkm_vctx { struct vma *vma; };
struct nvkm_cctx { struct nvkm_vctx *vctx; };
struct engine { struct { int type,inst; } subdev; };
struct nvkm_engn { struct engine *engine; };
struct nvkm_mmu_pt { struct nvkm_gpuobj *memory; u64 addr; };
struct nvkm_vmm {
    struct { struct nvkm_mmu_pt *pt[1]; } *pd;
    u64 limit;
    bool replay;
};
struct nvkm_vmm_map { u64 type,ctag,next; };
#define WARN_ON(x) assert(!(x))
#define nvkm_memory_target(m) NVKM_MEM_TARGET_VRAM
#define BIT(x) (1u<<(x))
#define BIT_ULL(x) (1ULL<<(x))
static void store64(struct nvkm_gpuobj *obj,unsigned at,u64 value) {
    nvkm_wo32(obj,at,lower_32_bits(value));
    nvkm_wo32(obj,at+4,upper_32_bits(value));
}
#define VMM_WO064(pt,vmm,offset,value) ((void)(vmm),store64((pt)->memory,offset,value))
#define nvkm_memory nvkm_gpuobj
#define nvkm_wo64 store64
#include "gr_mappings.h"

static void bind_context(struct nvkm_gpuobj *obj,u64 contextVA) {
    struct nvkm_chan chan={obj};
    struct vma gr={contextVA};
    struct nvkm_vctx vctx={&gr};
    struct nvkm_cctx cctx={&vctx};
    struct engine grEngine={{NVKM_ENGINE_GR,0}};
    struct nvkm_engn engn={&grEngine};
    gk104_ectx_bind(&engn,&cctx,&chan);
}

static void child(struct nvkm_mmu_pt *parent,u32 offset,struct nvkm_mmu_pt *pt) {
    u64 descriptor=0;
    assert(gp100_vmm_pde(pt,&descriptor));
    store64(parent->memory,offset,descriptor);
}

// Private ACR root in VRAM, coherent input pages in host memory. Select
// explicit privileged read-only flags, not the upstream mapping defaults.
void reference_acr(u64 root,u64 limit,u64 load,u64 unload,const u64 *pages,
                   uint8_t *instance,uint8_t *tables) {
    struct nvkm_gpuobj obj={instance,4096},memory[5];
    struct nvkm_mmu_pt pt[5];
    for (unsigned i=0;i<5;++i) {
        memory[i]=(struct nvkm_gpuobj){tables+i*4096,4096};
        pt[i]=(struct nvkm_mmu_pt){&memory[i],root+i*4096};
    }
    struct nvkm_vmm vmm={.limit=limit};
    __typeof__(*vmm.pd) dir={{&pt[0]}};
    vmm.pd=&dir;
    assert(!gp100_vmm_join(&vmm,&obj));
    child(&pt[0],0,&pt[1]);
    child(&pt[1],(load>>38 & 511)*8,&pt[2]);
    child(&pt[2],(load>>29 & 511)*8,&pt[3]);
    child(&pt[3],(load>>21 & 255)*16+8,&pt[4]);
    struct nvkm_vmm_map map={.next=4096>>4};
    flags(&map,gf100_vmm_aper(NVKM_MEM_TARGET_HOST),1,1,1,0);
    for (unsigned i=0;i<6;++i) {
        const u64 at=i==5 ? unload : load+4096*i;
        gp100_vmm_pgt_pte(&vmm,&pt[4],at>>12 & 511,1,&map,pages[i]);
    }
}

// Pinned NVKM encoders against a VRAM-backed page directory, not the
// host-backed root and user mappings in the later channel test.
void reference_first(u64 root,u64 contextVA,u64 limit,const u64 va[2],const u64 fb[2],
                     const unsigned counts[2],unsigned pages,uint8_t *instance,uint8_t *tables) {
    assert(pages>=8 && pages<=31);
    struct nvkm_gpuobj obj={instance,4096}, memory[31];
    struct nvkm_mmu_pt pt[31];
    for (unsigned i=0;i<pages;++i) {
        memory[i]=(struct nvkm_gpuobj){tables+i*4096,4096};
        pt[i]=(struct nvkm_mmu_pt){&memory[i],root+i*4096};
    }
    struct nvkm_vmm vmm={.limit=limit};
    __typeof__(*vmm.pd) dir={{&pt[0]}};
    vmm.pd=&dir;
    assert(!gp100_vmm_join(&vmm,&obj));
    bind_context(&obj,contextVA);
    struct nvkm_vmm_map map={.next=4096>>4};
    flags(&map,gf100_vmm_aper(NVKM_MEM_TARGET_VRAM),0,1,0,0);
    child(&pt[0],0,&pt[1]);
    unsigned next=6;
    for (unsigned r=0;r<2;++r) {
        struct nvkm_mmu_pt *pd1=&pt[2+r*2], *pd0=pd1+1;
        child(&pt[1],(va[r]>>38 & 511)*8,pd1);
        child(pd1,(va[r]>>29 & 511)*8,pd0);
        for (unsigned i=0;i<counts[r];i+=512) {
            assert(next<pages);
            const u64 address=va[r]+i*4096;
            child(pd0,(address>>21 & 255)*16+8,&pt[next]);
            gp100_vmm_pgt_pte(&vmm,&pt[next],0,min(counts[r]-i,512u),&map,fb[r]+i*4096);
            ++next;
        }
    }
    assert(next==pages);
}

void reference_mapping(u64 fb,u64 contextVA,unsigned pages,unsigned tables,
                       uint8_t *instance,uint8_t *pd0,uint8_t *leaves) {
    struct nvkm_gpuobj obj={instance,4096}, directory={pd0,4096};
    bind_context(&obj,contextVA);
    struct nvkm_vmm_map map={.next=4096>>4};
    flags(&map,gf100_vmm_aper(NVKM_MEM_TARGET_VRAM),0,1,0,0);
    u64 va=fb+tables*4096;
    for (unsigned i=0;i<tables;i++) {
        struct nvkm_gpuobj memory={leaves+i*4096,4096};
        struct nvkm_mmu_pt pt={&memory,fb+i*4096};
        const u32 n=min(pages,512u);
        u64 descriptor=0;
        assert(n && gp100_vmm_pde(&pt,&descriptor));
        store64(&directory,i*16+8,descriptor);
        memset(memory.memory,0,4096);
        gp100_vmm_pgt_pte(NULL,&pt,0,n,&map,va);
        va+=n*4096;
        pages-=n;
    }
    assert(!pages);
}

void reference_gr(unsigned gpcs, const unsigned count[6], const unsigned mask[6][3],
                  const u64 addresses[4], const u32 *source, unsigned bytes,
                  uint8_t *patch, uint8_t *out, unsigned *pairs, unsigned *attrib) {
    struct gf100_gr state={.func=&engine,.gpc_nr=gpcs,.firmware=1,.size=bytes,.data=source};
    assert(state.gpc_nr<=engine.gpc_nr && engine.ppc_nr==3);
    for (int g=0;g<state.gpc_nr;g++) {
        assert((int)count[g]<=engine.tpc_nr);
        state.tpc_total+=count[g];
        for (int p=0;p<engine.ppc_nr;p++) {
            if (!mask[g][p]) continue;
            state.ppc_mask[g]|=1<<p;
            int units=__builtin_popcount(mask[g][p]);
            state.ppc_tpc_nr[g][p]=units;
            if (units>state.ppc_tpc_max) state.ppc_tpc_max=units;
        }
    }
    struct nvkm_gpuobj mmio={patch,4096}, context={out,bytes}, *bound=NULL;
    struct vma pool={addresses[0]},bundle={addresses[1]},attr={addresses[2]},list={addresses[3]};
    struct gf100_gr_chan chan={&state,&mmio,0,&pool,&bundle,&attr,&list};
    struct nvkm_object object={&chan};
    memset(patch,0,mmio.limit);
    generate(&chan);
    assert(!(chan.mmio_nr&1));
    *pairs=chan.mmio_nr/2;
    *attrib=config.attrib_cb_size(&state);
    assert(!gf100_gr_chan_bind(&object,&context,4096,&bound) && bound==&context);
}
