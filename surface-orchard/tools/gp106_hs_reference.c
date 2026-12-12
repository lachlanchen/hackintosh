/* In-memory adapters for the hash-checked v6.12 loader arithmetic.
 * No kernel, device I/O, firmware execution or signature authentication. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#define __packed __attribute__((packed))
#define __aligned(n) __attribute__((aligned(n)))
#include "hs_fields.h"

struct firmware { const u8 *data; };
struct nvkm_acr { u64 shadow_start, wpr_start, wpr_end; };
struct nvkm_device { struct nvkm_acr *acr; };
struct nvkm_subdev { struct nvkm_device *device; };
struct nvkm_falcon { struct nvkm_subdev *owner, *user; u8 *dmem; };
struct nvkm_falcon_fw;
struct nvkm_falcon_fw_func {
    int (*signature)(struct nvkm_falcon_fw *, u32 *);
};
struct fake_vma { u64 addr; };
struct nvkm_falcon_fw {
    const struct nvkm_falcon_fw_func *func;
    struct { u8 *img; } fw;
    struct nvkm_falcon *falcon;
    struct fake_vma *vma;
    u32 sig_base_prd, sig_base_dbg, sig_base_img, sig_size, sig_nr;
    u8 *sigs, *boot;
    u32 boot_addr, boot_size;
    u32 nmem_base_img, nmem_base, nmem_size;
    u32 imem_base_img, imem_base, imem_size;
    u32 dmem_base_img, dmem_base, dmem_size, dmem_sign;
};

#define GFP_KERNEL 0
#define DMEM 1
#define ALIGN(x,n) (((x)+(n)-1)&~((n)-1))
#define kmalloc_array(n,z,gfp) calloc(n,z)
#define FLCNFW_DBG(...) ((void)0)
#define nvkm_printk_ok(a,b,c) ((void)(a),(void)(b),0)
#define printk(...) ((void)0)
#define WARN_ON(x) assert(!(x))
#define flcn_acr_desc_v1_dump(...) ((void)0)
#define flcn_bl_dmem_desc_v1_dump(...) ((void)0)
#define nvfw_bin_hdr(s,p) ((const struct nvfw_bin_hdr *)(p))
#define nvfw_hs_header(s,p) ((const struct nvfw_hs_header *)(p))
#define nvfw_hs_load_header(s,p) ((const struct nvfw_hs_load_header *)(p))
#define nvfw_bl_desc(s,p) ((const struct nvfw_bl_desc *)(p))
#define nvkm_firmware_put(blob) ((void)0)
#define nvkm_falcon_fw_dtor(fw) abort()

static struct firmware blobs[2];
static int nvkm_firmware_load_name(struct nvkm_subdev *owner, const char *name,
                                   const char *suffix, int ver, const struct firmware **blob)
{
    assert(owner && suffix[0]==0 && ver==0 && (!strcmp(name,"loader") || !strcmp(name,"image")));
    *blob=&blobs[!strcmp(name,"image")];
    return 0;
}

static void *kmemdup(const void *p, size_t n, int flags)
{
    assert(n==512 && !flags);
    void *out=malloc(n);
    return out ? memcpy(out,p,n) : NULL;
}

static int nvkm_falcon_fw_ctor(const struct nvkm_falcon_fw_func *ops, const char *name,
                                struct nvkm_device *dev, bool dma, const void *src, u32 n,
                                struct nvkm_falcon *falcon, struct nvkm_falcon_fw *fw)
{
    assert(dev && name && dma && src==blobs[1].data+512 && (n==16640 || n==2816));
    fw->func=ops;
    fw->falcon=falcon;
    fw->fw.img=calloc(1,n);
    assert(fw->fw.img);
    memcpy(fw->fw.img,src,n);
    return 0;
}

static int nvkm_falcon_pio_wr(struct nvkm_falcon *f, u8 *data, int a, int b, int mem, int offset,
                               size_t bytes, int c, int d)
{
    assert(!a && !b && !c && !d && mem==DMEM && !offset && bytes==76);
    memcpy(f->dmem,data,bytes);
    return 0;
}

#include "hs_ops.h"

_Static_assert(sizeof(struct flcn_bl_dmem_desc_v1)==76, "unexpected v1 record");
_Static_assert(sizeof(struct flcn_acr_desc_v1)<=4096, "unexpected ACR descriptor");

void orchard_hs_reference(const u8 *boot, const u8 *image, unsigned unload, u64 va, u64 shadow,
                          u8 *pages, u8 *loader, u8 *record, u32 *start)
{
    struct nvkm_acr acr={shadow,shadow+0x40000,shadow+0x80000};
    struct nvkm_device device={&acr};
    struct nvkm_subdev subdev={&device};
    struct nvkm_falcon falcon={&subdev,&subdev,record};
    struct fake_vma address={va};
    const struct nvkm_falcon_fw_func ops={0};  // production index
    struct nvkm_falcon_fw fw={.vma=&address};
    blobs[0].data=boot;
    blobs[1].data=image;
    int err=nvkm_falcon_fw_ctor_hs(&ops,"reference",&subdev,"loader","image",0,&falcon,&fw);
    assert(!err && fw.sig_nr==2 && fw.sig_size==16 && fw.boot_size==512);
    assert(!nvkm_falcon_fw_patch(&fw));
    if (!unload) assert(!gp102_acr_load_setup(&fw));
    assert(!gm200_acr_hsfw_load_bld(&fw));
    memcpy(pages,fw.fw.img,unload ? 2816 : 16640);
    memcpy(loader,fw.boot,fw.boot_size);
    *start=fw.boot_addr;
    free(fw.sigs);
    free(fw.boot);
    free(fw.fw.img);
    blobs[0].data=blobs[1].data=NULL;
}
