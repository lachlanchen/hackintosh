// SPDX-License-Identifier: MIT
// The original NVKM helpers run against arrays only. See gpu/gp106/NOTICE.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
#define GPC_MAX 32
#define TPC_MAX 256
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define max(a,b) ((a)>(b)?(a):(b))
#define hweight8(v) __builtin_popcount((u8)(v))
#define DIV_ROUND_UP(x,y) (((x)+(y)-1)/(y))

struct nvkm_device {
    unsigned read, nr, emit, capacity;
    const u32 *keys, *values;
    u32 *out_keys, *out_values;
};

static u32 nvkm_rd32(struct nvkm_device *d, u32 key) {
    assert(d->read < d->nr && d->keys[d->read] == key);
    return d->values[d->read++];
}

static void nvkm_wr32(struct nvkm_device *d, u32 key, u32 value) {
    assert(d->emit < d->capacity);
    d->out_keys[d->emit]=key;
    d->out_values[d->emit++]=value;
}

struct gf100_gr;
typedef void (*routine)(struct gf100_gr *);
struct gf100_grctx_func {
    void (*sm_id)(struct gf100_gr *, int, int, int);
    void (*tpc_nr)(struct gf100_gr *, int);
    bool skip_pd_num_tpc_per_gpc;
    routine r4060a8, rop_mapping, alpha_beta_tables, max_ways_evict, dist_skip_table;
    routine r406500, gpc_tpc_nr, r419f78, tpc_mask, smid_config;
};
struct gf100_gr_func {
    u8 gpc_nr, tpc_nr, ppc_nr;
    const struct gf100_grctx_func *grctx;
};
struct gf100_gr {
    struct { struct { struct { struct nvkm_device *device; } subdev; } engine; } base;
    const struct gf100_gr_func *func;
    u8 gpc_nr, tpc_max, tpc_total, tpc_nr[GPC_MAX];
    u8 ppc_total, ppc_nr[GPC_MAX], ppc_mask[GPC_MAX];
    u8 ppc_tpc_min, ppc_tpc_max;
    u8 ppc_tpc_mask[GPC_MAX][4], ppc_tpc_nr[GPC_MAX][4];
    u8 screen_tile_row_offset, tile[TPC_MAX], sm_nr;
    struct { u8 gpc, tpc; } sm[TPC_MAX];
};

#include "gr_routing.h"

// Accept only the bounded counts constructed by the exhaustive test. Never
// run the upstream code against arbitrary or fault-injected register data.
unsigned reference_routing(unsigned nr, const u32 *keys, const u32 *values, unsigned capacity,
                           u32 *out_keys, u32 *out_values) {
    struct nvkm_device dev={0,nr,0,capacity,keys,values,out_keys,out_values};
    struct gf100_gr gr={0};
    gr.func=&engine;
    gr.base.engine.subdev.device=&dev;
    const unsigned groups=values[0]&31;
    assert(groups && groups<=6 && nr==1+groups*4);
    for (unsigned i=0;i<groups;++i) assert(values[1+i*4]>0 && values[1+i*4]<=5);
    count(&gr,&dev);
    assert(dev.read==nr && gr.gpc_nr==groups);
    memset(gr.tile,0xff,sizeof(gr.tile));
    gm200_gr_oneinit_tiles(&gr);
    assert(!gm200_gr_oneinit_sm_id(&gr) && gr.sm_nr==gr.tpc_total);

    unsigned used[GPC_MAX]={0};
    for (unsigned i=0;i<gr.tpc_total;++i) {
        assert(gr.tile[i]<gr.gpc_nr);
        ++used[gr.tile[i]];
    }
    if (gr.tile[gr.tpc_total]!=0xff) return 0;
    for (unsigned g=0;g<gr.gpc_nr;++g)
        if (used[g]!=gr.tpc_nr[g]) return 0;
    gf100_grctx_generate_floorsweep(&gr);
    return dev.emit;
}
