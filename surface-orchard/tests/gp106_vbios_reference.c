// Compiles selected Linux v6.12 readers over valid synthetic fixtures only.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
struct nvkm_subdev { unsigned dummy; };
struct nvkm_bios {
    struct nvkm_subdev subdev;
    const u8 *data;
    u32 size, image0_size, imaged_addr;
    u16 bit_offset;
};
struct nvbios_image { u32 base, size; u8 type; bool last; };
struct nvbios_pcirT {
    u16 vendor_id, device_id;
    u8 class_code[3];
    u32 image_size;
    u16 image_rev;
    u8 image_type;
    bool last;
};
struct nvbios_npdeT { u32 image_size; bool last; };
struct bit_entry { u8 id, version; u16 length, offset; };
struct nvbios_pmuE { u8 type; u32 data; };
struct nvbios_pmuR {
    u32 init_addr_pmu, args_addr_pmu;
    u32 boot_addr, boot_addr_pmu, boot_size;
    u32 code_addr, code_addr_pmu, code_size;
    u32 data_addr, data_addr_pmu, data_size;
};
#define likely(v) (v)
#define unlikely(v) (v)
#define nvkm_error(obj, ...) ((void)(obj), (void)fprintf(stderr, __VA_ARGS__), assert(0))
#define nvkm_debug(obj, ...) ((void)(obj))
static u16 get_unaligned_le16(const u8 *p) { return p[0] | ((u16)p[1] << 8); }
static u32 get_unaligned_le32(const u8 *p) {
    return get_unaligned_le16(p) | ((u32)get_unaligned_le16(p + 2) << 16);
}
#include "operations.h"

static u32 physical(struct nvkm_bios *b, u32 address) {
    assert(nvbios_addr(b, &address, 1));
    return address;
}

static void program(struct nvkm_bios *b, u8 key, u32 *out) {
    struct nvbios_pmuR p;
    if (!nvbios_pmuRm(b, key, &p)) { assert(key == 1); return; }
    out[0] = physical(b, p.boot_addr); out[1] = p.boot_size;
    out[2] = physical(b, p.code_addr); out[3] = p.code_size;
    out[4] = physical(b, p.data_addr); out[5] = p.data_size;
    out[6] = p.init_addr_pmu; out[7] = p.args_addr_pmu;
    out[8] = p.boot_addr_pmu; out[9] = p.data_addr_pmu;
    assert(p.code_addr_pmu == p.boot_addr_pmu + p.boot_size);
}

void vbios_reference(const u8 *data, u32 size, u32 out[34]) {
    struct nvkm_bios bios = { .data = data, .size = size };
    struct nvbios_image im;
    u32 count = 0;
    while (nvbios_image(&bios, count, &im)) {
        if (!count) {
            assert(!nvbios_checksum(data, im.size));
            out[0] = bios.image0_size = im.size;
        } else if (im.type == 0xe0 && !out[1]) {
            out[1] = im.base;
            out[2] = im.size;
        }
        ++count;
    }
    // Linux chooses the first E0. Finish enumerating with physical
    // addresses, before enabling logical address translation for BIT.
    bios.imaged_addr = out[1];
    out[3] = count;
    out[4] = bios.bit_offset = nvbios_findstr(data, size, "\xff\xb8" "BIT", 5);
    struct bit_entry token;
    assert(!bit_entry(&bios, 'i', &token));
    out[5] = nvbios_rd32(&bios, token.offset);
    out[6] = nvbios_rd08(&bios, token.offset + 4);
    assert(!bit_entry(&bios, 'I', &token));
    out[7] = physical(&bios, nvbios_rd16(&bios, token.offset + 20));
    out[8] = nvbios_rd16(&bios, token.offset + 22);
    out[9] = physical(&bios, nvbios_rd16(&bios, token.offset + 24));
    out[10] = nvbios_rd16(&bios, token.offset + 26);
    u8 ver, hdr, rows, stride;
    out[11] = physical(&bios, nvbios_pmuTe(&bios, &ver, &hdr, &rows, &stride));
    out[12] = hdr + rows * stride;
    out[13] = nvbios_rd08(&bios, bios.bit_offset + 8) +
              nvbios_rd08(&bios, bios.bit_offset + 9) * nvbios_rd08(&bios, bios.bit_offset + 10);
    program(&bios, 4, out + 14);
    program(&bios, 1, out + 24);
}
