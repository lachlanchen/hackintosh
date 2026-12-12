// SPDX-License-Identifier: MIT
// Pinned Linux v6.12 NVKM routines operate on bounded host buffers only.
#include <assert.h>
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
