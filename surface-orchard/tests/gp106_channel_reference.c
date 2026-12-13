// SPDX-License-Identifier: MIT
// Pinned Nouveau memory writers use these host arrays. No MMIO or bus mapping.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "clc06f.h"
#include "clc1c0.h"

typedef uint32_t u32;
typedef uint64_t u64;
enum { NVKM_MEM_TARGET_VRAM, NVKM_MEM_TARGET_HOST, NVKM_MEM_TARGET_NCOH };
struct nvkm_memory { u64 addr; u32 target; uint8_t data[4096]; };
struct nvkm_chan {
    u32 id, runq;
    struct nvkm_memory *inst;
    struct { struct nvkm_memory *mem; u64 base; } userd;
};
struct nvkm_cgrp { u32 chan_nr, id; };
struct nvkm_mmu_pt { struct nvkm_memory *memory; u64 addr; };
struct nvkm_vmm {
    struct { struct nvkm_mmu_pt *pt[1]; } *pd;
    u64 limit;
    bool replay;
};
static void nvkm_wo32(struct nvkm_memory *m, u64 off, u32 v) {
    assert(off <= sizeof(m->data) - sizeof(v));
    memcpy(m->data + off, &v, sizeof(v));
}
static void nvkm_wo64(struct nvkm_memory *m, u64 off, u64 v) {
    assert(off <= sizeof(m->data) - sizeof(v));
    memcpy(m->data + off, &v, sizeof(v));
}
#define BIT_ULL(n) (UINT64_C(1) << (n))
#define WARN_ON(cond) assert(!(cond))
#define ilog2(n) (63 - __builtin_clzll(n))
#define lower_32_bits(x) ((u32)(x))
#define upper_32_bits(x) ((u32)((x) >> 32))
#define nvkm_memory_target(m) ((m)->target)
#define nvkm_memory_addr(m) ((m)->addr)
#define nvkm_kmap(m) ((void)(m))
#define nvkm_done(m) ((void)(m))
#include "operations.h"

// Use the NVIDIA bit ranges, not shifts from the implementation under test.
#define FIELD(range, value) (((u32)(value) & (UINT32_MAX >> (31 - ((1 ? range) - (0 ? range))))) << (0 ? range))
_Static_assert(sizeof(Nvc06fControl) == 512, "USERD size");
_Static_assert(offsetof(Nvc06fControl, GPGet) == 0x88 && offsetof(Nvc06fControl, GPPut) == 0x8c,
               "USERD progress offsets");

bool progress(unsigned bytes, unsigned get, unsigned put) {
    return bytes == sizeof(Nvc06fControl) && get == offsetof(Nvc06fControl, GPGet) &&
           put == offsetof(Nvc06fControl, GPPut);
}

bool reference(const uint8_t *instance, const uint8_t *userd, const uint8_t *runlist, const uint8_t *fifo,
               u64 inst, u64 pool, u64 root, unsigned id, unsigned group, unsigned q, u64 va,
               u64 commands, u64 stride, u64 limit) {
    struct nvkm_memory ram = {.addr = inst}, users = {.addr = pool}, list = {0}, ring = {0};
    struct nvkm_chan chan = {id, q, &ram, {&users, id * sizeof(Nvc06fControl)}};
    struct nvkm_cgrp cg = {1, group};
    struct nvkm_memory host = {.target = NVKM_MEM_TARGET_HOST};
    struct nvkm_mmu_pt pt = {&host, root};
    struct nvkm_vmm vmm = {.limit = limit};
    __typeof__(*vmm.pd) directory = {{&pt}};
    vmm.pd = &directory;
    assert(!gp100_vmm_join(&vmm, &ram));
    assert(!gk104_chan_ramfc_write(&chan, va, 256 * NVC06F_GP_ENTRY__SIZE, 1, false));
    gk110_runl_insert_cgrp(&cg, &list, 0);
    gp100_runl_insert_chan(&chan, &list, 8);
    const u32 bind = 256 * NVC06F_GP_ENTRY__SIZE;
    nvkm_wo32(&ring, bind, FIELD(NVC06F_DMA_INCR_OPCODE, NVC06F_DMA_INCR_OPCODE_VALUE) |
              FIELD(NVC06F_DMA_INCR_COUNT, 1) | FIELD(NVC06F_DMA_INCR_SUBCHANNEL, 1) |
              FIELD(NVC06F_DMA_INCR_ADDRESS, NVC1C0_SET_OBJECT / 4));
    nvkm_wo32(&ring, bind+4, FIELD(NVC1C0_SET_OBJECT_CLASS_ID, PASCAL_COMPUTE_B));
    for (unsigned i = 0; i <= 24; ++i) {
        u64 addr = i ? commands + (i - 1) * stride : va + bind;
        u32 pos = i * NVC06F_GP_ENTRY__SIZE;
        nvkm_wo32(&ring, pos, FIELD(NVC06F_GP_ENTRY0_GET, addr >> 2));
        nvkm_wo32(&ring, pos+4, FIELD(NVC06F_GP_ENTRY1_GET_HI, addr >> 32) |
                  FIELD(NVC06F_GP_ENTRY1_LENGTH, i ? 9 : 2) |
                  FIELD(NVC06F_GP_ENTRY1_PRIV, NVC06F_GP_ENTRY1_PRIV_USER));
    }
    return !memcmp(instance, ram.data, sizeof(ram.data)) && !memcmp(runlist, list.data, 16) &&
           !memcmp(fifo, ring.data, sizeof(ring.data)) && !memcmp(userd, users.data, sizeof(Nvc06fControl));
}
