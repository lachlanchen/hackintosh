// Host-only reference harness. The generated includes contain hash-pinned
// upstream structures and computations. All memory calls target local arrays.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t s64;
#define __packed __attribute__((packed))
#define ALIGN(v, n) (((v) + (n) - 1) & ~((n) - 1))
#include "fields.h"
_Static_assert(sizeof(struct flcn_bl_dmem_desc_v1)==76, "GR loader");
_Static_assert(sizeof(struct flcn_bl_dmem_desc_v2)==84, "SEC2 loader");

struct nvkm_acr { uint8_t wpr[256]; };
struct chip { u32 emem_addr; };
struct microcontroller { const struct chip *func; };
struct nvkm_acr_lsfw {
    struct { u32 img; } offset;
    const struct microcontroller *falcon;
    u32 bootloader_size, bootloader_imem_offset, app_size, app_start_offset, app_imem_entry;
    u32 app_resident_code_offset, app_resident_code_size, app_resident_data_offset, app_resident_data_size;
    u32 ucode_size, data_size;
};
static void nvkm_wobj(uint8_t *p, u32 off, const void *src, size_t bytes) {
    assert(off == 0 && bytes <= 256);
    memcpy(p,src,bytes);
}
static void nvkm_robj(const uint8_t *p, u32 off, void *dst, size_t bytes) {
    assert(off == 0 && bytes <= 256);
    memcpy(dst,p,bytes);
}
#define flcn_bl_dmem_desc_v1_dump(subdev, hdr) ((void)0)
#define flcn_bl_dmem_desc_v2_dump(subdev, hdr) ((void)0)
#include "operations.h"

int main(void) {
    uint8_t desc[656];
    struct nvfw_ls_desc_head head;
    const struct chip sec2 = {0x01000000};
    const struct microcontroller controller = {&sec2};
    if (fread(desc,1,sizeof(desc),stdin)!=sizeof(desc)) return 2;
    memcpy(&head,desc,sizeof(head));
    for (unsigned index=0; index<3; ++index) {
        struct nvkm_acr_lsfw image = {0};
        struct nvkm_acr acr = {0};
        if (index == 0) {
            image.falcon=&controller;
            image.offset.img=4096;
            nvkm_acr_lsfw_from_desc(&head,&image);
            gp102_sec2_acr_bld_write_1(&acr,0,&image);
        } else {
            image.offset.img=index==1 ? 114688 : 139264;
            image.app_start_offset=256;
            image.app_resident_code_size=ALIGN(index==1 ? 20927 : 13307, 256);
            image.app_resident_data_offset=image.app_resident_code_size;
            image.app_resident_data_size=ALIGN(index==1 ? 2256 : 1832, 256);
            gm200_gr_acr_bld_write(&acr,0,&image);
        }
        for (unsigned sample=0;sample<2;++sample) {
            if (sample) {
                if (!index) gp102_sec2_acr_bld_patch_1(&acr,0,INT64_C(0x100000000));
                else gm200_gr_acr_bld_patch(&acr,0,INT64_C(0x100000000));
            }
            uint8_t expected[256];
            if (fread(expected,1,256,stdin)!=256) return 2;
            if (memcmp(expected,acr.wpr,256)) return 10 + 2*index + sample;
        }
    }
    return getchar()==EOF && !ferror(stdin) ? 0 : 2;
}
