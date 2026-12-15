// SPDX-License-Identifier: MIT
// The pinned reference sees a trace of three offsets, never a device.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

typedef uint32_t u32;
typedef uint64_t u64;
struct nvkm_device { bool locked; unsigned count; u32 *trace; };
struct nv50_instmem {
    struct { struct { struct nvkm_device *device; } subdev; bool *lock; } base;
    u64 addr;
};
struct nv50_instobj { struct nv50_instmem *imem; u64 ram; };
struct nvkm_memory { struct nv50_instobj object; };
#define nv50_instobj(m) (&(m)->object)
#define nvkm_memory_addr(x) (x)
#define unlikely(x) (x)
#define spin_lock_irqsave(p,f) do { assert(!**(p)); **(p)=true; (f)=1; } while (0)
#define spin_unlock_irqrestore(p,f) do { assert(**(p) && (f)==1); **(p)=false; } while (0)

static void nvkm_wr32(struct nvkm_device *d,u32 reg,u32 data) {
    assert(d->locked && d->count<2);
    if (!d->count) {
        d->trace[0]=reg;
        d->trace[1]=data;
    } else {
        assert(data==2);
        d->trace[2]=reg;
    }
    ++d->count;
}
static u32 nvkm_rd32(struct nvkm_device *d,u32 reg) {
    assert(d->locked && d->count==2);
    d->trace[3]=reg;
    ++d->count;
    return 0;
}
// Only the two slow accessors are compiled, not the mapping code.
#include "gp106_window.h"

void reference_window(u64 pool,u32 channel,u32 *trace) {
    struct nvkm_device d={.trace=trace};
    struct nv50_instmem window={.base={.subdev.device=&d,.lock=&d.locked},.addr=UINT64_MAX};
    struct nvkm_memory memory={{&window,pool}};
    nv50_instobj_wr32_slow(&memory,512u*channel+0x8c,2);
    assert(!d.locked && !nv50_instobj_rd32_slow(&memory,512u*channel+0x88));
    assert(!d.locked && d.count==3);
}
