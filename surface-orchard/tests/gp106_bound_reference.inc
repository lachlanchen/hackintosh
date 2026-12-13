// SPDX-License-Identifier: MIT
// Minimal test environment for the original GP104 context main. Compile
// the converters and the direct-write branch of the context callbacks.
struct vma { u64 addr; };
struct gf100_gr_chan {
    struct gf100_gr *gr;
    void *mmio;
    u32 mmio_nr;
    struct vma *pagepool, *bundle_cb, *attrib_cb, *unknown;
};
typedef void (*configure)(struct gf100_gr *);
struct gf100_grctx_func {
    void (*bundle)(struct gf100_gr_chan *,u64,u32);
    u32 bundle_size, bundle_min_gpm_fifo_depth, bundle_token_limit;
    void (*pagepool)(struct gf100_gr_chan *,u64);
    u32 pagepool_size;
    u32 (*attrib_cb_size)(struct gf100_gr *);
    void (*attrib_cb)(struct gf100_gr_chan *,u64,u32);
    void (*attrib)(struct gf100_gr_chan *);
    u32 attrib_nr_max, attrib_nr, alpha_nr_max, alpha_nr, gfxp_nr;
    configure unkn,r419ea8,r419cb8,r418800,r419eb0,r419e00,r418e94,r419a3c,r408840,r419c0c;
    void (*patch_ltc)(struct gf100_gr_chan *);
    void (*r400088)(struct gf100_gr *,bool);
    void (*unknown)(struct gf100_gr_chan *,u64,u32);
    unsigned unknown_size;
    const struct gf100_gr_pack *hub,*gpc_0,*zcull,*gpc_1,*tpc,*ppc,*icmd,*mthd,
                               *sw_veid_bundle_init,*sw_bundle64_init;
};
struct gf100_gr_func {
    int gpc_nr,tpc_nr,ppc_nr;
    const struct gf100_grctx_func *grctx;
    configure init_419bd8;
};
#define unlikely(x) (x)
#define min(a,b) ((a)<(b)?(a):(b))
#define nvkm_wo32(...) abort()

extern void compare_update(unsigned,unsigned,u32,u32,u32);
static u32 nvkm_mask(struct nvkm_device *d,u32 key,u32 mask,u32 value) {
    const int timeout=key==0x404154;
    compare_update(d->position++,timeout ? 5 : 3,key,mask,value);
    return timeout ? d->timeout : 0;
}
static void nvkm_mc_unk260(struct nvkm_device *d,unsigned enabled) {
    compare_update(d->position++,4,0,0,enabled);
}
static void gf100_grctx_generate_floorsweep(struct gf100_gr *gr) {
    for (unsigned i=0;i<gr->routes;++i)
        nvkm_wr32(gr->base.engine.subdev.device,gr->routeKeys[i],gr->routeValues[i]);
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "gr_bound_reference.h"
#pragma clang diagnostic pop

extern unsigned reference_routing(unsigned,const u32 *,const u32 *,unsigned,u32 *,u32 *);

unsigned replay_bound(const u8 *data,const u32 *keys,const u32 *values,
                      const u64 *buffers,u32 timeout) {
    struct nvkm_device d={.phase=5,.timeout=timeout};
    u32 routeKeys[256],routeValues[256];
    struct gf100_gr gr={.func=&engine,.gpc_nr=2,.tpc_total=10};
    gr.base.engine.subdev.device=&d;
    assert(values[0]==2 && values[1]==5 && values[5]==5);
    gr.routes=reference_routing(9,keys,values,256,routeKeys,routeValues);
    assert(gr.routes);
    gr.routeKeys=routeKeys;
    gr.routeValues=routeValues;
    for (int g=0;g<2;++g) for (int p=0;p<3;++p) {
        const int n=__builtin_popcount(values[2+4*g+p]);
        if (n) gr.ppc_mask[g]|=1<<p;
        gr.ppc_tpc_nr[g][p]=n;
        if (n>gr.ppc_tpc_max) gr.ppc_tpc_max=n;
    }
    struct gf100_gr_pack *pack[4]={0};
    convert(data,pack);
    gr.sw_ctx=pack[1];
    gr.bundle=pack[2];
    gr.method=pack[3];
    struct vma pool={buffers[0]},bundle={buffers[1]},attr={buffers[2]};
    struct gf100_gr_chan channel={&gr,NULL,0,&pool,&bundle,&attr,NULL};
    gf100_grctx_generate_main(&channel);
    assert(!channel.mmio_nr);
    for (unsigned i=0;i<4;++i) vfree(pack[i]);
    return d.position;
}
