// SPDX-License-Identifier: MIT
// Reference mailbox methods see local request records, never hardware.
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdint.h>

typedef uint32_t u32;
typedef uint64_t u64;

struct nvkm_device {
    u32 *words;
    unsigned n, field;
    u32 replies[6];
};
struct gf100_gr {
    struct { struct { struct { struct nvkm_device *device; } subdev; } engine; } base;
    u32 size, size_zcull, size_pm;
    bool firmware;
};
struct nvkm_gpuobj { u64 addr, pointer; };
struct nvkm_vma { u64 addr; };

static void record(struct nvkm_device *d, u32 phase, u32 value) {
    assert(d->n<6 && d->field==phase);
    d->words[3*d->n+d->field]=value;
    if (++d->field==3) { ++d->n; d->field=0; }
}
static void nvkm_wr32(struct nvkm_device *d, u32 reg, u32 value) {
    switch (reg) {
    case 0x409800: assert(!value); record(d,0,UINT32_MAX); break;
    case 0x409500: record(d,1,value); break;
    case 0x409504: record(d,2,value); break;
    default: assert(false);
    }
}
static void nvkm_mask(struct nvkm_device *d, u32 reg, u32 mask, u32 value) {
    assert(reg==0x409800 && !value);
    record(d,0,mask);
}
static u32 nvkm_rd32(struct nvkm_device *d, u32 reg) {
    assert(reg==0x409800 && d->n>=2 && d->n<=6 && !d->field);
    return d->replies[d->n-1];
}

static void nvkm_wo32(struct nvkm_gpuobj *o, u32 address, u32 value) {
    assert(address==0x210 || address==0x214);
    o->pointer |= (u64)value<<((address-0x210)*8);
}
#define lower_32_bits(x) ((u32)(x))
#define upper_32_bits(x) ((u32)((x)>>32))
#define nvkm_kmap(o) ((void)(o))
#define nvkm_done(o) ((void)(o))
#define nvkm_msec(d, t, ...) do { assert((t)==2000); __VA_ARGS__ } while (0)
#include "gr_fecs.h"

int reference_fecs(u64 instance, u64 va, u32 bytes, u32 bind, u32 save,
                   u64 *pointer, u32 *words) {
    struct nvkm_device d = {words,0,0,{0,bytes,0x3000,0x2800,bind,save}};
    struct gf100_gr gr = {.base.engine.subdev.device=&d, .firmware=true};
    struct nvkm_gpuobj inst={instance,0};
    struct nvkm_vma ctx={va};
    assert(!discover(&gr) && gr.size==bytes && gr.size_zcull==0x3000 && gr.size_pm==0x2800);
    int ret=capture(&gr,&inst,&ctx);
    *pointer=inst.pointer;
    return ret;
}

// Record the reference FIFO commit against an in-memory pair. No PCI I/O.
struct nvkm_fifo {
    struct { struct { struct nvkm_device *device; } subdev; } engine;
    bool lock;
};
struct nvkm_runl { struct nvkm_fifo *fifo; unsigned id; };
struct nvkm_memory { u64 addr; unsigned target; };
enum { NVKM_MEM_TARGET_VRAM, NVKM_MEM_TARGET_NCOH };
static void capture_word(struct nvkm_device *d, u32 reg, u32 data, bool held) {
    assert(held && d->n<2 && reg==0x002270+d->n*4);
    d->words[d->n++]=data;
}
#define nvkm_memory_addr(p) ((p)->addr)
#define nvkm_memory_target(p) ((p)->target)
#define WARN_ON(c) assert(!(c))
#define spin_lock_irq(p) do { assert(!*(p)); *(p)=true; } while (0)
#define spin_unlock_irq(p) do { assert(*(p)); *(p)=false; } while (0)
#define nvkm_wr32(d,reg,data) capture_word(d,reg,data,fifo->lock)
#include "gp106_runlist.h"

void reference_runlist(u64 offset, u32 route, u32 *words) {
    struct nvkm_device device={.words=words};
    struct nvkm_fifo fifo={.engine.subdev.device=&device};
    struct nvkm_runl runl={&fifo,route};
    struct nvkm_memory memory={offset,NVKM_MEM_TARGET_VRAM};
    gk104_runl_commit(&runl,&memory,0,2);
    assert(!fifo.lock && device.n==2);
}
