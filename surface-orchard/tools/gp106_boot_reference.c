/* SPDX-License-Identifier: MIT
 * Host-only adapters for the pinned Falcon C routines. No MMIO or DMA.
 * The boot code and descriptor are produced by the separate HS oracle. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
static bool warn(bool fail) { assert(!fail); return fail; }
#define WARN_ON(x) warn(!!(x))
#define FLCN_DBG(...) ((void)type)
#define FLCN_ERRON(f, failed, ...) ((void)mbox1, !!(failed))
#define nvkm_printk_ok(...) false
#define printk(...) ((void)0)
#define BIT(x) (1u<<(x))
#define min(a,b) ((a)<(b) ? (a) : (b))
#define fallthrough __attribute__((fallthrough))
/* The successful reference device reaches each requested state immediately. */
#define nvkm_msec(dev, ms, ...) ({ int rc=0; do { __VA_ARGS__ rc=-1; } while(0); rc; })

struct nvkm_falcon;
#include "pio-types.h"
struct ports {
    const struct nvkm_falcon_func_pio *imem_pio,*dmem_pio,*emem_pio;
    u32 emem_addr,debug;
    void (*bind_inst)(struct nvkm_falcon *,int,u64);
    int (*bind_stat)(struct nvkm_falcon *,bool);
    bool bind_intr;
    void (*start)(struct nvkm_falcon *);
};
struct nvkm_falcon {
    const struct ports *func;
    struct { u32 limit; } code;
    u32 registers[1024],*out,count,capacity,mailbox;
    bool alias,halted;
};
struct nvkm_falcon_fw {
    struct nvkm_falcon *falcon;
    const u64 *inst;
    struct { struct { int memory; } mem; const u8 *img; } fw;
    const struct options { int (*load_bld)(struct nvkm_falcon_fw *); } *func;
    const u8 *boot,*descriptor;
    u32 boot_addr,boot_size,nmem_base_img,nmem_base,nmem_size;
    u32 imem_base_img,imem_base,imem_size,dmem_base_img,dmem_base,dmem_size;
};
enum { NVKM_MEM_TARGET_VRAM, NVKM_MEM_TARGET_HOST, NVKM_MEM_TARGET_NCOH };
#define nvkm_memory_target(x) _Generic((x), const u64 *: NVKM_MEM_TARGET_VRAM, int *: NVKM_MEM_TARGET_HOST)
#define nvkm_memory_addr(x) (*(x))

static u32 nvkm_falcon_rd32(struct nvkm_falcon *f,u32 r) {
    assert(!(r%4) && r<sizeof(f->registers));
    return f->registers[r/4];
}
static void nvkm_falcon_wr32(struct nvkm_falcon *f,u32 r,u32 v) {
    assert(!(r%4) && r<sizeof(f->registers) && f->count<f->capacity);
    f->out[2*f->count]=r;
    f->out[2*f->count+1]=v;
    ++f->count;
    if (r==4) {
        f->registers[8/4]&=~v;
        return;
    }
    f->registers[r/4]=v;
    if (r==0xa4 || r==0x480) {
        f->registers[0xdc/4]=0x5000;
        if (f->func->bind_intr) f->registers[8/4]|=8;
    }
    if (r==0x58) f->registers[0xdc/4]=0;
    if (r==0x100 && !f->halted) {
        f->registers[r/4]=f->alias ? 0x50 : 0x10;
        f->registers[8/4]|=16;
        f->registers[0x40/4]=f->mailbox;
        f->halted=true;
    }
}
static void nvkm_falcon_mask(struct nvkm_falcon *f,u32 reg,u32 bits,u32 value) {
    nvkm_falcon_wr32(f,reg,(nvkm_falcon_rd32(f,reg)&~bits)|value);
}
struct nvkm_subdev { bool inth; };
struct nvkm_engine { struct nvkm_subdev subdev; };
struct nvkm_sec2 { struct nvkm_engine engine; struct nvkm_falcon falcon; int initmsg,running; };
#define nvkm_sec2(e) ((struct nvkm_sec2 *)(e))
#define atomic_set(p,v) (*(p)=(v))
static int nvkm_falcon_get(struct nvkm_falcon *f,struct nvkm_subdev *s) {
    assert(f->halted && !s->inth);
    return 0;
}
static void nvkm_inth_allow(bool *enabled) { *enabled=true; }
static void nvkm_falcon_start(struct nvkm_falcon *f) { f->func->start(f); }
#include "boot-ops.h"

static int descriptor(struct nvkm_falcon_fw *fw) {
    return nvkm_falcon_pio_wr(fw->falcon,fw->descriptor,0,0,DMEM,0,76,0,false);
}

unsigned oracleBoot(u32 *out,unsigned capacity,u64 instance,u32 hwcfg,u32 seed,
                    const u8 *code,const u8 *dmem,u32 vector,bool unload,bool service,bool alias) {
    struct nvkm_sec2 owner={0};
    struct nvkm_falcon *f=&owner.falcon;
    f->func=unload ? &pmu_ports : &sec2_ports;
    f->code.limit=(hwcfg&511)*256;
    f->alias=alias;
    f->out=out;
    f->capacity=capacity;
    f->mailbox=unload ? unload_ok : load_ok;
    const u32 masked[]={0x48,0x58,0x90,0xa4,0x604};
    for (unsigned i=0;i<sizeof(masked)/sizeof(*masked);++i) f->registers[masked[i]/4]=seed;
    const struct options ops={descriptor};
    u32 alignedCode[128],alignedData[19];
    memcpy(alignedCode,code,sizeof(alignedCode));
    memcpy(alignedData,dmem,sizeof(alignedData));
    struct nvkm_falcon_fw fw={.falcon=f,.inst=&instance,.func=&ops,.boot=(const u8 *)alignedCode,
        .boot_size=sizeof(alignedCode),.descriptor=(const u8 *)alignedData,.boot_addr=vector};
    assert(!gm200_flcn_fw_load(&fw));
    assert(!gm200_flcn_fw_boot(&fw,NULL,NULL,f->mailbox,unload ? unload_clear : load_clear));
    if (service) {
        assert(!unload && !nvkm_sec2_init(&owner.engine));
        assert(owner.running && !owner.initmsg && owner.engine.subdev.inth);
    }
    return f->count;
}
