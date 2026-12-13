// SPDX-License-Identifier: MIT
// Compile the pinned v6.12 pack converters and GR table loops with a
// transcript sink. All observations are local; no I/O or hardware polling.
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
struct nvkm_blob { void *data; size_t size; };
struct nvkm_device { unsigned phase, position; u32 timeout; };
struct gf100_gr_func;
struct gf100_gr_pack;
struct gf100_gr {
    struct { struct { struct { struct nvkm_device *device; } subdev; } engine; } base;
    const struct gf100_gr_func *func;
    int gpc_nr, tpc_total, ppc_tpc_max, ppc_mask[6], ppc_tpc_nr[6][3];
    struct gf100_gr_pack *sw_ctx, *bundle, *bundle_veid, *bundle64, *method;
    const u32 *routeKeys, *routeValues;
    unsigned routes;
};
extern void compare_step(unsigned, unsigned, unsigned, u32, u32);
static void nvkm_wr32(struct nvkm_device *d,u32 offset,u32 value) {
    compare_step(d->position++,d->phase,0,offset,value);
}
static u32 nvkm_rd32(struct nvkm_device *d,u32 offset) {
    compare_step(d->position++,d->phase,2,offset,4);
    return 0;
}
static void gf100_gr_wait_idle(struct gf100_gr *gr) {
    struct nvkm_device *d=gr->base.engine.subdev.device;
    compare_step(d->position++,d->phase,1,0,0);
}
#define upper_32_bits(x) ((u32)((x)>>32))
#define nvkm_msec(d,ms,body) do { assert((ms)==2000); body } while (0)
#define vzalloc(n) calloc(1,n)
#define vfree(p) free(p)
#include "gr_program_reference.h"

static void convert(const u8 *data,struct gf100_gr_pack **pack) {
    const size_t sizes[]={312*8,518*12,960*8,1536*8};
    for (unsigned i=0;i<4;++i) {
        struct nvkm_blob blob={malloc(sizes[i]),sizes[i]};
        assert(blob.data);
        memcpy(blob.data,data,blob.size);
        int err=i==1 ? gk20a_gr_aiv_to_init(&blob,&pack[i]) :
                i==3 ? gk20a_gr_av_to_method(&blob,&pack[i]) :
                       gk20a_gr_av_to_init(&blob,&pack[i]);
        assert(!err && pack[i]);
        data+=blob.size;
        free(blob.data);
    }
}

unsigned replay_tables(const u8 *data) {
    struct nvkm_device d={0};
    struct gf100_gr gr={0};
    gr.base.engine.subdev.device=&d;
    struct gf100_gr_pack *pack[4]={0};
    convert(data,pack);
    d.phase=0; gf100_gr_mmio(&gr,pack[0]);
    d.phase=1; gf100_gr_mmio(&gr,pack[1]);
    d.phase=2; gf100_gr_icmd(&gr,pack[2]);
    d.phase=3; gf100_gr_icmd(&gr,NULL);
    d.phase=4; gf100_gr_mthd(&gr,pack[3]);
    for (unsigned i=0;i<4;++i) vfree(pack[i]);
    return d.position;
}

#include "gp106_bound_reference.inc"
