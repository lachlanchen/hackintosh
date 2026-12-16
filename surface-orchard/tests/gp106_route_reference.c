// SPDX-License-Identifier: MIT
// Supply storage for the upstream readers/constructor. Reads outside
// the fixed table, count and membership windows fail the host test.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef uint32_t u32;
enum { NVKM_ENGINE_GR=1, NVKM_ENGINE_CE, NVKM_ENGINE_MSPDEC, NVKM_ENGINE_MSPPP,
       NVKM_ENGINE_MSVLD, NVKM_ENGINE_MSENC, NVKM_ENGINE_VIC, NVKM_ENGINE_SEC2,
       NVKM_ENGINE_NVENC, NVKM_ENGINE_NVDEC, NVKM_SUBDEV_IOCTRL, NVKM_SUBDEV_GSP,
       NVKM_ENGINE_NVJPG, NVKM_ENGINE_SW };
struct nvkm_top_device {
    int type,inst,addr,fault,engine,runlist,intr,reset;
};
struct nvkm_device {
    const u32 *device,*queue;
    u32 count,channels;
    struct nvkm_top *top;
};
struct nvkm_subdev { struct nvkm_device *device; };
struct nvkm_top {
    struct nvkm_subdev subdev;
    struct nvkm_top_device device[64];
    int n;
};
struct nvkm_runq { struct nvkm_fifo *fifo; int id; };
struct nvkm_runl {
    bool allocated;
    int id,runq_nr;
    struct nvkm_runq *runq[2];
    int type[16],inst[16];
};
struct nvkm_engn_func { int kind; };
static const struct nvkm_engn_func gf100_engn_sw={1}, ce={2}, other={3};
struct nvkm_fifo_func { const struct nvkm_engn_func *engn_ce,*engn; };
struct nvkm_fifo {
    struct { struct nvkm_subdev subdev; } engine;
    const struct nvkm_fifo_func *func;
    struct nvkm_runq queue[32];
    struct nvkm_runl list[16];
    int nr;
};

static u32 nvkm_rd32(struct nvkm_device *d, u32 reg) {
    if (reg==0x2004) return d->count;
    if (reg==0x2008) return d->channels;
    assert(!(reg%4));
    if (reg>=0x22700 && reg<0x22800) return d->device[(reg-0x22700)/4];
    assert(reg>=0x2390 && reg<0x2390+4*(d->count&255));
    return d->queue[(reg-0x2390)/4];
}
static struct nvkm_top_device *nvkm_top_device_new(struct nvkm_top *t) {
    assert(t->n<64);
    struct nvkm_top_device *d=t->device+t->n++;
    d->engine=d->runlist=d->fault=d->intr=d->reset=-1;
    return d;
}
static struct nvkm_runl *nvkm_runl_get(struct nvkm_fifo *f,int i,int last) {
    assert(i==last && i>=0 && i<16);
    return f->list[i].allocated ? f->list+i : NULL;
}
static struct nvkm_runl *nvkm_runl_new(struct nvkm_fifo *f,int i,int last,int flags) {
    assert(i==last && i>=0 && i<16 && !flags);
    f->list[i].allocated=true;
    f->list[i].id=i;
    return f->list+i;
}
static void nvkm_runl_add(struct nvkm_runl *r,int i,const struct nvkm_engn_func *fn,int type,int inst) {
    assert(i>=0 && i<16 && !r->type[i]);
    assert(fn==(type==NVKM_ENGINE_SW ? &gf100_engn_sw : type==NVKM_ENGINE_CE ? &ce : &other));
    r->type[i]=type;
    r->inst[i]=inst;
}

#define nvkm_list_foreach(item,array,link,cond) \
    for ((item)=*(array); (item)<*(array)+device->top->n; ++(item)) if (cond)
#define nvkm_runq_foreach_cond(q,f,cond) \
    for ((q)=(f)->queue; (q)<(f)->queue+(f)->nr; ++(q)) if (cond)
#define nvkm_trace(...) ((void)0)
#define nvkm_debug(...) ((void)0)
#define IS_ERR(x) (!(x))
#define PTR_ERR(x) (-ENOMEM)
#define BIT(n) (1u<<(n))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define WARN_ON(c) do_not_warn(!!(c))
static bool do_not_warn(bool c) { assert(!c); return c; }
#define fallthrough __attribute__((fallthrough))
#include "operations.h"

bool sec2_reference(const u32 *device,unsigned base,unsigned reset,unsigned irq,unsigned fault) {
    struct nvkm_top top={0};
    struct nvkm_device d={device,NULL,0,0,&top};
    top.subdev.device=&d;
    assert(!gk104_top_parse(&top));
    int found=0;
    for (int i=0;i<top.n;++i) {
        const struct nvkm_top_device *e=top.device+i;
        if (e->type!=NVKM_ENGINE_SEC2) continue;
        if (found || e->inst || e->addr!=(int)base || e->reset!=(int)reset ||
            e->intr!=(int)irq || e->fault!=(int)fault) return false;
        ++found;
    }
    return found==1;
}

bool domain_reference(const u32 *device,unsigned instance,unsigned reset,unsigned irq,unsigned fault) {
    struct nvkm_top top={0};
    struct nvkm_device d={device,NULL,0,0,&top};
    top.subdev.device=&d;
    assert(!gk104_top_parse(&top));
    for (int i=0;i<top.n;++i) {
        const struct nvkm_top_device *e=top.device+i;
        if (e->type==NVKM_ENGINE_CE && e->inst==(int)instance)
            return e->reset==(int)reset && e->intr==(int)irq && e->fault==(int)fault;
    }
    return false;
}

u32 enable_reference(const u32 *device,unsigned instance) {
    struct nvkm_top top={0};
    struct nvkm_device d={device,NULL,0,0,&top};
    top.subdev.device=&d;
    assert(!gk104_top_parse(&top));
    for (int i=0;i<top.n;++i) {
        const struct nvkm_top_device *e=top.device+i;
        if (e->type==NVKM_ENGINE_CE && e->inst==(int)instance && e->reset>=0)
            return BIT(e->reset);
    }
    return 0;
}

bool route_reference(const u32 *device, const u32 *queue, u32 count, u32 channels,
                     unsigned capacity, unsigned index, unsigned engine, unsigned list, u32 members) {
    struct nvkm_top top={0};
    struct nvkm_device d={device,queue,count,channels,&top};
    top.subdev.device=&d;
    const struct nvkm_fifo_func func={&ce,&other};
    struct nvkm_fifo f={0};
    f.engine.subdev.device=&d;
    f.func=&func;
    f.nr=gm200_fifo_runq_nr(&f);
    assert(f.nr>=1 && f.nr<=32 && list<16 && engine<16);
    for (int i=0;i<f.nr;++i) f.queue[i]=(struct nvkm_runq){&f,i};
    if (gm200_fifo_chid_nr(&f)!=(int)capacity || gk104_top_parse(&top) || gk104_fifo_runl_ctor(&f)) return false;
    struct nvkm_runl *r=&f.list[list];
    u32 mask=0;
    for (int i=0;i<r->runq_nr;++i) mask|=BIT(r->runq[i]->id);
    const bool gr=index==4;
    return r->allocated && mask==members && r->type[engine]==(gr?NVKM_ENGINE_GR:NVKM_ENGINE_CE) &&
           r->inst[engine]==(gr?0:(int)index);
}
