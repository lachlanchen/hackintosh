/* SPDX-License-Identifier: MIT
 * Host only. Call unmodified PIO routines extracted in a temporary folder
 * from the pinned driver. Compare the ordered words and port addresses. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
static bool warn(bool failure) { assert(!failure); return failure; }
#define WARN_ON(x) warn(!!(x))
#define FLCN_DBG(...) ((void)type)
#define nvkm_printk_ok(...) false
#define printk(...) ((void)0)
#define BIT(x) (1u<<(x))
#define min(a,b) ((a)<(b) ? (a) : (b))
#define fallthrough __attribute__((fallthrough))
struct nvkm_falcon;
#include "pio-types.h"
struct ports {
    const struct nvkm_falcon_func_pio *imem_pio,*dmem_pio,*emem_pio;
    u32 emem_addr;
    struct { u32 head,tail,stride; } cmdq,msgq;
};

struct nvkm_falcon {
    const struct ports *func;
    u32 control,mode,data;
    u32 expected[8];
    unsigned index,count;
    bool selected,writing;
};

static void nvkm_falcon_wr32(struct nvkm_falcon *f,u32 address,u32 value) {
    if (!f->selected) {
        assert(address==f->control && value==f->mode);
        f->selected=true;
        return;
    }
    assert(f->writing && address==f->data && f->index<f->count);
    assert(f->expected[f->index++]==value);
}

static u32 nvkm_falcon_rd32(struct nvkm_falcon *f,u32 address) {
    assert(f->selected && !f->writing && address==f->data && f->index<f->count);
    return f->expected[f->index++];
}
#include "pio-routines.h"

void oracleCursor(u32 head,u32 tail,bool command) {
    assert(head==(command ? gp102.cmdq.head : gp102.msgq.head));
    assert(tail==(command ? gp102.cmdq.tail : gp102.msgq.tail));
}

void oraclePio(u32 address,const u8 *bytes,unsigned length,bool write,u32 control,u32 mode,u32 data) {
    u32 aligned[8]={0};
    struct nvkm_falcon f={.func=&gp102,.control=control,.mode=mode,.data=data,
                          .count=length/4,.writing=write};
    assert(length && length<=sizeof(aligned) && !(length%4));
    memcpy(f.expected,bytes,length);
    if (write) {
        memcpy(aligned,bytes,length);
        assert(!nvkm_falcon_pio_wr(&f,(const u8 *)aligned,0,0,DMEM,address,length,0,false));
    } else {
        assert(!nvkm_falcon_pio_rd(&f,0,DMEM,address,(const u8 *)aligned,0,length));
        assert(!memcmp(aligned,bytes,length));
    }
    assert(f.selected && f.index==f.count);
}
