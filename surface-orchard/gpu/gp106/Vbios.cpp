#ifdef ORCHARD_EFI_CACHE_SURVEY
#if defined(KERNEL) || defined(ORCHARD_COLD_JOB) || defined(ORCHARD_BANK_REPLAY) || defined(ORCHARD_COLD_BANK)
#error "Cache observations must not be used for board initialization"
#endif
// Separate diagnostic object. The ordinary reader still makes the decision.
#define ORCHARD_BOARD_OWNER
#define ORCHARD_BOARD_MIRROR
#define ORCHARD_BOARD_SPAN
#define ORCHARD_BOARD_PROOF
#define ORCHARD_BOARD_STEP
#define ORCHARD_BOARD_BRIDGE
#define ORCHARD_BOARD_TRAILER
#define ORCHARD_BOARD_SHAPE
#endif
#include "Vbios.hpp"
#if defined(ORCHARD_HOST_PREOS) && defined(ORCHARD_EFI_CACHE_SURVEY)
#include "DirectWords.hpp"
#include "ProgramWords.hpp"
#endif
#if defined(ORCHARD_COLD_BANK) || defined(ORCHARD_BANK_REPLAY)
#include "BankReference.hpp"
#ifdef ORCHARD_COMPARE_PACKING
#include "DevinitLayout.hpp"
#endif
#ifdef KERNEL
#include <libkern/crypto/sha2.h>
#else
#include <CommonCrypto/CommonDigest.h>
#endif
#endif
#ifdef ORCHARD_BOARD_TRAILER
#include "DevinitLayout.hpp"
#include "BootLimits.h"
#ifdef ORCHARD_BOARD_SHAPE
#include "BoardFootprint.hpp"
#endif
#ifndef ORCHARD_BOARD_BRIDGE
#error "Sizing requires the Bridge image classifier"
#endif
#endif

namespace orchard {
namespace vbios {
namespace {
using firmware::Bytes;

uint16_t le16(const uint8_t *p) {
    return uint16_t(p[0] | (uint16_t(p[1]) << 8));
}
uint32_t le32(const uint8_t *p) {
    return le16(p) | (uint32_t(le16(p + 2)) << 16);
}
bool sumZero(const uint8_t *p, uint32_t bytes) {
    uint8_t sum = 0;
    for (uint32_t i = 0; i < bytes; ++i) sum += p[i];
    return !sum;
}

struct Reader {
    Bytes file;
    Layout layout;
    Extent reserved[20];
    unsigned count;
#if defined(ORCHARD_COLD_BANK) || defined(ORCHARD_BANK_REPLAY)
    bool reviewed=false;
#endif
#ifdef ORCHARD_BOARD_OWNER
    const char *applicationStage="descriptor";
#ifdef ORCHARD_BOARD_MIRROR
    const char *imageStage="conflicting-primary";
#ifdef ORCHARD_BOARD_SPAN
    const char *identity="primary-device";
#ifdef ORCHARD_BOARD_PROOF
    uint32_t *evidence=nullptr;
#ifdef ORCHARD_BOARD_STEP
    uint16_t bankDevice=0;
#ifdef ORCHARD_BOARD_TRAILER
    bool vendorTrailer=false;
#ifdef ORCHARD_BOARD_SHAPE
    uint32_t infoDevice=0;
#if defined(ORCHARD_EFI_CACHE_SURVEY) && defined(ORCHARD_HOST_PREOS)
    bool nested=false;
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif

    bool claim(Extent region) {
        if (!region.bytes || !file.has(region.offset, region.bytes) || count == 20) return false;
        for (unsigned i = 0; i < count; ++i) {
            const Extent other = reserved[i];
            if (region.offset < other.offset + other.bytes &&
                other.offset < region.offset + region.bytes) return false;
        }
        reserved[count++] = region;
        return true;
    }

    // Logical offsets above the primary map to the E0 image, skipping
    // intervening EFI images. Do not let a field straddle the boundary.
    bool resolve(uint32_t addr, uint32_t size, Extent &out) const {
        if (!addr || !size) return false;
        Extent image = layout.primary;
        if (addr >= image.bytes) {
            addr -= image.bytes;
            image = layout.extension;
        }
        if (addr >= image.bytes || size > image.bytes - addr) return false;
        out = {image.offset + addr, size};
        return true;
    }

    Result images();
    Result records();
    bool app(uint32_t addr, Application &app);
    bool devinitInterface();
    Result directory(uint32_t addr);
};

#if defined(ORCHARD_BOARD_SPAN) || defined(ORCHARD_COLD_BANK) || defined(ORCHARD_BANK_REPLAY)
// A shared EFI driver may name other boards in its PCI 3.0 list. Never
// use a list to identify the executable primary or the E0 data bank.
bool efiDevice(const uint8_t *head, const uint8_t *data, uint32_t bytes,
               uint32_t end, uint32_t declared) {
    if (le16(head)!=0xaa55 || le32(head+4)!=0xef1 || le16(head+10)!=0x8664 ||
        le16(head+12)>1 || le32(data)!=0x52494350 || le16(data+4)!=0x10de ||
        (data[15]!=3 && (data[13] || data[14] || data[15])) ||
        le16(head+2)*512u!=declared || declared>bytes) return false;
    const uint32_t payload=le16(head+22);
    if (payload<end || payload>=declared) return false;
    const uint32_t hdr=le16(data+10);
    if (data[12]==0 && hdr==24) return le16(data+6)==0x1c20;
    if (data[12]!=3 || hdr!=28) return false;
    const uint32_t list=le16(data+8);
    if (!list) return le16(data+6)==0x1c20;
    const uint32_t first=uint32_t(data-head)+list;
    if (first<end || (first&1) || first>=payload) return false;
    bool found=false;
    for (uint32_t pos=first; pos+2<=payload && pos-first<=512; pos+=2) {
        const auto id=le16(head+pos);
        if (!id) return found;
        if (id==0xffff || (id==0x1c20 && found)) return false;
        if (id==0x1c20) found=true;
    }
    return false;
}
#endif

#if (defined(ORCHARD_EFI_CACHE_SURVEY) && defined(ORCHARD_HOST_PREOS)) || defined(ORCHARD_GP106_NESTED)
bool privateSpan(Bytes file,uint32_t start,uint32_t bytes,uint32_t ext) {
    return ext>=start && ext+20<=start+bytes && file.has(start,bytes) &&
        file.is(ext,0x4544504e) && le16(file.p+ext+4)==0x101 &&
        le16(file.p+ext+6)==20 && le16(file.p+ext+8)*512u==bytes && !file.p[ext+10];
}

// On the captured Surface the first PCIR span contains four NPDE images.
// Walk that inner chain below, but independently validate the outer PCI
// boundary and the *following* EFI image. Never address a BIT field there.
bool trailingEfi(Bytes file,uint32_t outer) {
    if (file.size!=0x80000 || !file.has(outer,512)) return false;
    const uint8_t *head=file.p+outer;
    const uint32_t off=le16(head+24);
    if (off<26 || !file.has(outer+off,28)) return false;
    const uint8_t *d=head+off;
    const uint32_t bytes=le16(d+16)*512u, ext=(off+28+15)&~15u;
    if (le16(d+10)!=28 || d[12]!=3 || !file.is(outer+off+4,0x1c2010de) ||
        le16(d+8) || d[13] || d[14]!=2 || d[15]!=3 || d[20]!=3 || d[21]!=0x80 || !file.has(outer,bytes) ||
        ext+16>bytes || !file.is(outer+ext,0x4544504e) ||
        le16(head+ext+4)!=0x100 || le16(head+ext+6)!=16 || le16(head+ext+8)*512u!=bytes ||
        head[ext+10]!=0x80 || !efiDevice(head,d,bytes,ext+16,bytes)) return false;
    return sumZero(head,bytes);
}
#endif

Result Reader::images() {
    uint32_t start = maxBytes;
    bool foreign = false;
    for (uint32_t i = 0; file.has(i, 512); i += 512) {
        if (le16(file.p + i) != 0xaa55) continue;
        const uint32_t pcir = i + le16(file.p + i + 0x18);
        if (!file.has(pcir, 24) || !file.is(pcir, 0x52494350) || file.p[pcir + 20]) continue;
        if (!file.is(pcir + 4, 0x1c2010de)) { foreign = true; continue; }
        if (start != maxBytes) return Result::ambiguous;
        start = i;
    }
    if (start == maxBytes) return foreign ? Result::wrongDevice : Result::malformed;

    for (unsigned index = 0; index < 8; ++index) {
        if (!file.has(start, 512)) return Result::malformed;
        const uint8_t *head = file.p + start;
        const uint16_t sig = le16(head);
        if (sig != 0xaa55 && sig != 0xbb77 && sig != 0x4e56) return Result::malformed;
        const uint32_t pcir = start + le16(head + 0x18);
        if (pcir < start + 0x1a || !file.has(pcir, 24) ||
            (!file.is(pcir, 0x52494350) && !file.is(pcir, 0x5344504e) &&
             !file.is(pcir, 0x53494752))) return Result::malformed;
        const uint8_t *data = file.p + pcir;
#ifndef ORCHARD_BOARD_SPAN
        if (!file.is(pcir + 4, 0x1c2010de) || data[15] != 3) return Result::wrongDevice;
#endif
        const uint32_t hdr = le16(data + 10);
        const uint8_t type = data[20];
        uint32_t bytes = le16(data + 16) * 512u;
        bool last = (data[21] & 0x80) || type == 0x70;
        if (hdr < 24 || !bytes || !file.has(start, bytes) || pcir + hdr > start + bytes)
            return Result::malformed;
        uint32_t end = pcir + hdr;
        const uint32_t npde = (end + 15) & ~15u;
        if (type != 0x70 && npde < start + bytes && file.is(npde, 0x4544504e)) {
            if (npde + 11 > start + bytes) return Result::malformed;
            bytes = le16(file.p + npde + 8) * 512u;
            last = file.p[npde + 10] & 0x80;
            end = npde + 11;
        }
        if (end > start + bytes || !file.has(start, bytes) ||
            !claim({start, end - start})) return Result::malformed;
#ifdef ORCHARD_BOARD_SPAN
#ifdef ORCHARD_BOARD_STEP
        // Proof observed a second non-primary E0. In diagnostic mode only,
        // keep the first as the BIT address bank, like Nouveau. Never join
        // payloads or resolve a pointer into a subsequent image.
        const bool npds=file.is(pcir,0x5344504e) && le16(data+4)==0x10de &&
                        !data[13] && !data[14] && !data[15];
#if defined(ORCHARD_EFI_CACHE_SURVEY) && defined(ORCHARD_EFI_CHAIN)
        const bool trailerRecord=type==0x70;
#ifdef ORCHARD_HOST_PREOS
        // The host-only reader can also recognize primary/E0/E0/70,
        // then EFI. PCIR and NPDE must agree on the end of the trailer.
        if (index==1 && type==0xe0) {
            if (layout.primary.offset || file.size!=0x80000) return Result::malformed;
            const uint32_t main=le16(file.p+24), ext=(main+28+15)&~15u;
            const uint32_t list=main+le16(file.p+main+8);
            if (!privateSpan(file,0,start,ext) || file.p[main+13] || file.p[main+14]!=2 ||
                list<ext+20 || (list&1) || list+2>start || le16(file.p+list) ||
                !claim({ext+11,9}) || !claim({list,2})) return Result::malformed;
            nested=true;
        }
        if (nested) {
            const uint32_t main=le16(file.p+24);
            const uint32_t outer=le16(file.p+main+16)*512u;
            if (index>3 || trailerRecord!=(index==3) || file.p[main+21] ||
                !file.is(main+4,0x1c2010de) || file.p[main+12]!=3 || le16(file.p+main+10)!=28 ||
                hdr!=24 || data[12] || le16(data+8) || data[21] ||
                start+bytes>outer || le16(data+16)*512u!=bytes || !sumZero(head,bytes) ||
                (!trailerRecord && (!privateSpan(file,start,bytes,npde) || !claim({npde+11,9}))) ||
                (trailerRecord && file.is(npde,0x4544504e)) ||
                (trailerRecord && (start+bytes!=outer || !trailingEfi(file,outer))))
                return Result::malformed;
        }
        if (!nested && index<2) {
#else
        if (index<2) {
#endif
            if (sig!=0xaa55 || !file.is(pcir,0x52494350) || type!=(index ? 3 : 0) || last)
                return Result::malformed;
        } else if (sig!=0x4e56 || !npds || (!trailerRecord && type!=0xe0) ||
                   last!=trailerRecord || le16(data+6)!=(trailerRecord ? 0 : 0x1c00)) {
            return Result::malformed;
        }
#endif
        if (bankDevice && (type==0xe0 || type==0x70)) {
            const auto device=le16(data+6);
#ifdef ORCHARD_BOARD_TRAILER
            // A terminal NVIDIA NPDS record, never an address bank. Refuse
            // the sizing survey if an earlier bank was already inconsistent.
            vendorTrailer=type==0x70 && npds && !device && !(*evidence>>8);
#endif
            const bool trailer=type==0x70 && file.is(pcir,0x5344504e) &&
                               !le32(data+4) && !data[13] && !data[14] && !data[15];
            if (!trailer && (!npds || device!=bankDevice)) {
#ifdef ORCHARD_BOARD_BRIDGE
                // Classify the first disagreement but never resolve an
                // address through it. bankDevice implies a diagnostic sink
                // and a permanent wrongDevice verdict for this image.
                if (!(*evidence>>8)) {
                    const uint32_t sigClass=file.is(pcir,0x52494350) ? 1 :
                                            file.is(pcir,0x5344504e) ? 2 : 3;
                    const uint32_t vendor=le16(data+4);
                    const uint32_t vendorClass=!vendor ? 0 : vendor==0x10de ? 1 : vendor==0xffff ? 2 : 3;
                    const uint32_t deviceClass=!device ? 0 : device==0x1c20 ? 1 : device==0xffff ? 2 : 3;
                    const uint32_t classCode=!data[15] ? 0 : data[15]==3 ? 1 : 2;
                    *evidence|=(sigClass<<14)|(vendorClass<<12)|(deviceClass<<10)|(classCode<<8)|
                               (uint32_t(type==0x70)<<16)|(uint32_t(device!=bankDevice)<<17)|
                               (uint32_t(data[13] || data[14])<<18);
                }
#else
                identity="extension-chain";
                return Result::wrongDevice;
#endif
            }
            ++layout.images;
            if (last) return Result::layoutOnly;
            start+=bytes;
            continue;
        }
#endif
        const bool id=file.is(pcir+4,0x1c2010de);
        const bool list=type==3 && data[12]==3 && le16(data+8);
        if ((!id || data[15]!=3 || list) &&
            !(index && type==3 && efiDevice(head,data,bytes,end-start,le16(data+16)*512u))) {
            identity=!index ? (id ? "primary-class" : "primary-device") :
                type==3 ? (list ? "efi-list" : id ? "efi-class" : "efi-device") :
                type==0xe0 ? (id ? "extension-class" : "extension-device") :
                (id ? "aux-class" : "aux-device");
#ifdef ORCHARD_BOARD_PROOF
            // E0 supplies data for primary-image offsets. Diagnose the
            // remaining structure in scratch, but never export this layout.
            if (evidence && index && type==0xe0 && !layout.primary.offset &&
                !layout.extension.bytes && !*evidence) {
                auto field=[](uint16_t value,uint16_t expected) -> unsigned {
                    return !value ? 0 : value==expected ? 1 : value==0xffff ? 2 : 3;
                };
                const unsigned signature=file.is(pcir,0x52494350) ? 1 :
                                         file.is(pcir,0x5344504e) ? 2 : 3;
                const unsigned kind=!data[15] ? 0 : data[15]==3 ? 1 : 2;
                *evidence=(signature<<6)|(field(le16(data+4),0x10de)<<4)|
                          (field(le16(data+6),0x1c20)<<2)|kind;
#ifdef ORCHARD_BOARD_STEP
                if (npds && *evidence==0x9c) bankDevice=le16(data+6);
#endif
            } else
#endif
                return Result::wrongDevice;
        }
#endif
        if (!index) {
            if (type) return Result::malformed;
            if (!sumZero(head, bytes)) return Result::checksum;
            layout.primary = {start, bytes};
        } else if (type == 0xe0) {
#ifdef ORCHARD_BOARD_MIRROR
            if (layout.extension.bytes) imageStage="conflicting-extension";
#endif
            if (layout.extension.bytes) return Result::ambiguous;
            layout.extension = {start, bytes};
        } else if (type != 3 && type != 0x70) return Result::malformed;
        layout.images++;
        if (last) return Result::layoutOnly;
        start += bytes;
    }
    return Result::malformed;
}

Result Reader::records() {
    const uint32_t start = layout.primary.offset, end = start + layout.primary.bytes;
    uint32_t pos = 0;
    for (uint32_t i = start; i + 6 <= end; ++i) {
        if (le16(file.p + i) != 0xb8ff || !file.is(i + 2, 0x00544942)) continue;
        if (pos) return Result::ambiguous;
        pos = i;
    }
    if (!pos) return Result::missingBit;
    if (pos + 12 > end) return Result::unsupportedBit;
    const uint8_t *p = file.p + pos;
    layout.bit = {pos, 12u + 6u * p[10]};
    if (le16(p + 6) != 0x100 || p[8] != 12 || p[9] != 6 ||
        pos + layout.bit.bytes > end || !claim(layout.bit)) return Result::unsupportedBit;
    if (!sumZero(p, 12)) return Result::checksum;

    Extent version{}, init{}, falcon{};
#ifdef ORCHARD_BOARD_SHAPE
    bool infoV2=false;
#endif
    for (unsigned i = 0; i < p[10]; ++i) {
        const uint8_t *t = p + 12 + i * 6;
        Extent *record;
        switch (t[0]) {
        case 'i':
            if ((t[1] != 1 && t[1] != 2) || le16(t + 2) < 5) return Result::unsupportedBit;
            record = &version;
#ifdef ORCHARD_BOARD_SHAPE
            infoV2=t[1]==2;
#endif
            break;
        case 'I':
            if (t[1] != 1 || le16(t + 2) < 28) return Result::initData;
            record = &init;
            break;
        case 'p':
            if (t[1] != 2 || le16(t + 2) < 4) return Result::falconTable;
            record = &falcon;
            break;
        default:
            continue;
        }
        if (record->bytes) return Result::ambiguous;
        if (!resolve(le16(t + 4), le16(t + 2), *record) || !claim(*record))
            return Result::unsupportedBit;
    }
    if (!version.bytes || !init.bytes || !falcon.bytes) return Result::missingBit;
    layout.version = le32(file.p + version.offset);
    layout.oem = file.p[version.offset + 4];
#ifdef ORCHARD_BOARD_SHAPE
    // envytools nvbios/info.c: BIT 'i' v2 reports the PCI product at
    // 0x17. Not the deprecated BIT 'B' board number. Never an authority.
    if (infoV2 && version.bytes>=0x19)
        infoDevice=0x10000u|le16(file.p+version.offset+0x17);
#endif
#ifdef ORCHARD_BOARD_BRIDGE
    if (evidence && (*evidence>>8)) {
        *evidence|=1u<<19;
        if (layout.version==0x86066200 && layout.oem==1) *evidence|=1u<<20;
    }
#endif
    const uint8_t *r = file.p + init.offset;
    if (!resolve(le16(r + 20), le16(r + 22), layout.tables) ||
        !resolve(le16(r + 24), le16(r + 26), layout.scripts) ||
        !claim(layout.tables) || !claim(layout.scripts)) return Result::initData;
    return directory(le32(file.p + falcon.offset));
}

bool Reader::app(uint32_t addr, Application &app) {
    Extent desc{};
    if (!resolve(addr, 0x30, desc)) return false;
    const uint8_t *p = file.p + desc.offset;
    const uint32_t stored = le32(p), loaded = le32(p + 0x14);
    const uint32_t origin = le32(p + 0x10), begin = le32(p + 0x18);
    const uint32_t secure = le32(p + 0x1c), code = le32(p + 0x20);
    const uint32_t delta = le32(p + 0x24), dmem = le32(p + 0x28), data = le32(p + 0x2c);
    const uint32_t boot = secure - begin;
    // In v1 a clear low bit denotes a size, not a versioned header.
    // Require the Nouveau and nvgpu interpretations of the boot split,
    // IMEM base and file offsets to agree, including gaps and padding.
    if ((stored & 1) || !stored || stored > maxBytes || stored != le32(p + 4) ||
        begin || secure <= begin || boot > stored || !code || code > stored - boot ||
        loaded != boot + code || delta < loaded || delta > stored ||
        !data || data > stored - delta ||
        !resolve(addr, 0x30 + stored, desc) || !claim(desc) ||
        secure > UINT32_MAX - code || origin > UINT32_MAX - (secure + code) ||
        dmem > UINT32_MAX - data) return false;
    const uint32_t start = desc.offset + 0x30;
    app = {{start, boot}, {start + boot, code}, {start + delta, data},
           le32(p + 8), le32(p + 12), origin + begin, dmem};
    // This is a virtual entry, not a file offset. The metadata reader
    // also accepts zero-based tags. Direct IMEM placement is stricter.
    const bool direct = app.entry >= app.imem && app.entry - app.imem < loaded;
    return (direct || app.entry < loaded) && app.args <= data && data - app.args >= 4;
}

bool Reader::devinitInterface() {
    const Application &a = layout.devinit;
    // Nouveau reads the first entry pointer at args + 8 as a PMU
    // address. nvgpu treats it as a byte offset into the data image.
    // Accept only records for which the two lookups are equivalent.
    if (a.dmem || (a.args & 3) || a.data.bytes - a.args < 12) return false;
    const uint8_t *data = file.p + a.data.offset;
    const uint8_t *table = data + a.args;
    if (table[0] != 1 || table[1] != 4 || table[2] != 8 || !table[3] ||
        4u + 8u * table[3] > a.data.bytes - a.args) return false;
#if defined(ORCHARD_BOARD_OWNER) || defined(ORCHARD_COLD_BANK) || defined(ORCHARD_BANK_REPLAY)
    // A single boot-status slot may precede DEVINIT.
    // Do not guess the meaning or size of any other leading interface.
    const bool second=le32(table+4)!=1;
#ifndef ORCHARD_BOARD_OWNER
    if (second && !reviewed) return false;
#endif
    if (second && (table[3]!=2 || le32(table+4)!=3 || le32(table+12)!=1)) return false;
    const uint32_t offset=le32(table+(second ? 16 : 8));
    if (!second) {
        for (unsigned i=1;i<table[3];++i)
            if (le32(table+4+8*i)==1) return false;
    }
#else
    if (le32(table+4)!=1) return false;
    for (unsigned i = 1; i < table[3]; ++i)
        if (le32(table + 4 + 8 * i) == 1) return false;
    const uint32_t offset = le32(table + 8);
#endif
    if ((offset & 3) || offset > a.data.bytes || a.data.bytes - offset < 56) return false;
    const uint8_t *record = data + offset;
    const uint32_t size = le16(record + 2);
    if (le16(record) != 1 || size < 56 || size > a.data.bytes - offset ||
        (offset < a.args + 4 + 8 * table[3] && a.args < offset + size) ||
        le16(record + 28) != layout.scripts.bytes) return false;
#if defined(ORCHARD_BOARD_OWNER) || defined(ORCHARD_COLD_BANK) || defined(ORCHARD_BANK_REPLAY)
    if (second) {
        const uint32_t status=le32(table+8);
        if ((status&3) || status>a.data.bytes-4 ||
            (status<a.args+20 && a.args<status+4) ||
            (status<offset+size && offset<status+4)) return false;
        Extent tables{},scripts{};
        if (!resolve(le32(record+12),layout.tables.bytes,tables) || tables.offset!=layout.tables.offset ||
            !resolve(le32(record+20),layout.scripts.bytes,scripts) || scripts.offset!=layout.scripts.offset)
            return false;
    }
#endif
    const uint32_t t = le32(record + 8), s = le32(record + 16);
    if (t < a.data.bytes || s < a.data.bytes || ((t | s) & 3) ||
        t > UINT32_MAX - layout.tables.bytes || s > UINT32_MAX - layout.scripts.bytes ||
        (t < s + layout.scripts.bytes && s < t + layout.tables.bytes)) return false;
    layout.tableBase = t;
    layout.scriptBase = s;
    return true;
}

Result Reader::directory(uint32_t addr) {
    Extent &dir = layout.directory;
    if (!resolve(addr, 4, dir)) return Result::falconTable;
    const uint8_t *p = file.p + dir.offset;
    const unsigned header = p[1], stride = p[2], entries = p[3];
    if (p[0] != 1 || header < 6 || stride < 6 || !entries ||
        !resolve(addr, header + stride * entries, dir) || !claim(dir))
        return Result::falconTable;
    if ((p[4] || p[5]) && (p[4] != 1 || p[5] != 48)) return Result::falconTable;
    for (unsigned i = 0; i < entries; ++i) {
        const uint8_t *row = p + header + i * stride;
        if (row[0] != 4 && row[0] != 1) continue;
        if (row[1] != 1) return Result::falconTable;
        Application &record = row[0] == 4 ? layout.devinit : layout.preos;
        if (record.boot.bytes) return Result::ambiguous;
        if (!app(le32(row + 2), record)) return Result::application;
    }
#ifdef ORCHARD_BOARD_OWNER
    applicationStage=!layout.devinit.boot.bytes ? "no-devinit" :
        layout.devinit.dmem ? "dmem-origin" : "interface";
#endif
    return layout.devinit.boot.bytes && devinitInterface() ? Result::layoutOnly : Result::application;
}
}

#ifdef ORCHARD_EFI_CACHE_SURVEY
#ifdef ORCHARD_EFI_PACKING
#include "BankChecks.inc"
#endif
// This is a comparison with the structural report on the Surface, not a
// firmware pin. A truncated PCI cache must never be padded from another bank.
#ifdef ORCHARD_EFI_CHAIN
bool surfaceCacheRecord(Bytes file,CacheGeometry *summary) {
    if (summary) *summary={};
#else
bool surfaceCacheRecord(Bytes file) {
#endif
    if (!file.p || !file.size || file.size>0x90000 || file.size%512) return false;
    Reader reader{file,{}, {},0};
    uint32_t signature=0;
    reader.evidence=&signature;
    const auto &l=reader.layout;
    if (reader.images()!=Result::layoutOnly || l.primary.offset || !l.extension.bytes ||
        !reader.vendorTrailer || reader.bankDevice!=0x1c00 || reader.records()!=Result::layoutOnly ||
        signature!=0x1b909c || l.version!=0x86066200 || l.oem!=1 || reader.infoDevice!=0x10000 ||
        l.tables.bytes%4!=2 || l.scripts.bytes%4!=1) return false;
    // Reject a second or incomplete primary even if its PCI ID differs.
    for (uint32_t i=512;i<file.size;i+=512) {
        if (le16(file.p+i)!=0xaa55) continue;
#ifdef ORCHARD_HOST_PREOS
        if (reader.nested && i!=le16(file.p+le16(file.p+24)+16)*512u) return false;
#endif
        const uint32_t ptr=i+le16(file.p+i+24);
        if (!file.has(ptr,24) || (file.is(ptr,0x52494350) && !file.p[ptr+20])) return false;
    }
#ifdef ORCHARD_EFI_CHAIN
    if (l.images<4 || l.images>8) return false;
    if (summary && (file.size==0x80000 || file.size==0x90000)) {
        const auto size=survey::measure(l,reader.bankDevice);
        *summary={uint32_t(l.images-3),size.init,size.combined};
#ifdef ORCHARD_HOST_PREOS
        if (reader.nested) {
            // The NPDS trailer ends the private walk before EFI.
            summary->nested=true;
            summary->banks=l.images-2;
            const auto &p=l.preos;
            summary->opaquePreos=p.data.bytes && file.p[p.data.offset+p.args]!=1;
        }
#endif
#ifdef ORCHARD_EFI_PACKING
        // This does not check a reference pin or expose an executable
        // layout. A short cache, unusable placement or ambiguous source
        // cannot yield even a zero conflict mask.
        if (size.init) {
            using Check=CacheGeometry::Check;
            uint32_t product=UINT32_MAX;
            if (!sameBiosData(reader,summary->biosData)) summary->check=Check::biosConflict;
            else if (!samePointers(reader,&product) || product) summary->check=Check::pointers;
            else {
                summary->check=Check::measured;
                summary->conflicts=packingConflicts(reader);
#ifdef ORCHARD_HOST_PREOS
                if (summary->biosData) summary->words=compareSurfaceWords(reader,summary->conflicts,size.init);
                if (summary->nested && summary->biosData && size.combined &&
                    !(summary->conflicts&preosWord))
                    compareSurfaceProgram(reader,l.preos,size.combined,summary->preosProgram);
#endif
            }
        }
#endif
    }
#endif
    return true;
}
#else
#if defined(ORCHARD_COLD_BANK) || defined(ORCHARD_BANK_REPLAY)
#include "BankAgreement.inc"
#endif

#ifdef ORCHARD_BOARD_AUDIT
bool closedPrefix(Bytes file) {
    if (!file.p || !file.size || file.size>maxBytes || file.size%4096) return false;
    // The image walker ignores PCIR pointers past its end. Those bytes
    // might still exist on the card; never truncate such a candidate.
    for (uint32_t i=0;i<file.size;i+=512)
        if (le16(file.p+i)==0xaa55 && !file.has(i+le16(file.p+i+0x18),24)) return false;
    Reader reader{file, {}, {}, 0};
    return reader.images()==Result::layoutOnly && reader.layout.primary.offset==0;
}
#endif

#ifdef ORCHARD_BOARD_OWNER
Result inspect(Bytes file, Layout &output) {
    const char *reason=nullptr;
    return inspectBoard(file,output,reason);
}

#ifdef ORCHARD_BOARD_TRAILER
Result inspectBoard(Bytes file, Layout &output,const char *&reason,uint32_t *evidence,TrailerSizing *sizing) {
    const bool fullWindow=file.size==0x90000;
    if (sizing) *sizing={};
    if (evidence) *evidence=0;
#elif defined(ORCHARD_BOARD_PROOF)
Result inspectBoard(Bytes file, Layout &output,const char *&reason,uint32_t *evidence) {
    if (evidence) *evidence=0;
#else
Result inspectBoard(Bytes file, Layout &output,const char *&reason) {
#endif
    reason="image-range";
#ifdef ORCHARD_BOARD_MIRROR
    // Only the complete, twice-compared EEPROM aperture can establish a
    // repeat. A second header alone is not evidence of an alias. Parse
    // only one bank, never resolve a pointer into a subsequent copy.
    if (file.p && file.size==0x90000 && le16(file.p)==0xaa55) {
        for (uint32_t bank=0x10000;bank<=0x80000;bank*=2) {
            if (le16(file.p+bank)!=0xaa55) continue;
            uint32_t pos=bank;
            while (pos<file.size && file.p[pos]==file.p[pos-bank]) ++pos;
            if (pos!=file.size) continue;
            // No primary signature in this bank may borrow its PCIR
            // from the next copy and disappear when the span is cut.
            bool split=false;
            for (uint32_t i=0;i<bank;i+=512)
                if (le16(file.p+i)==0xaa55 && i+le16(file.p+i+0x18)+24u>bank)
                    split=true;
            if (split) break;
            file.size=bank;
            break;
        }
    }
#endif
#elif defined(ORCHARD_COLD_BANK)
Result inspect(Bytes file, Layout &output) {
#ifdef ORCHARD_GP106_NESTED
    return reviewBank(file,nestedCatalog,output);
#elif defined(ORCHARD_COLD_SURFACE)
    return reviewBank(file,surfaceCatalog,output);
#else
    return reviewBank(file,catalog,output);
#endif
}
// Keep the original reader available for checking that a reviewed
// extension is still rejected by an ordinary transfer build.
static Result inspectStandard(Bytes file, Layout &output) {
#else
Result inspect(Bytes file, Layout &output) {
#endif
    output = {};
    if (!file.p || file.size > maxBytes) return Result::malformed;
    Reader reader{file, {}, {}, 0};
#ifdef ORCHARD_BOARD_PROOF
    reader.evidence=evidence;
#endif
    Result result = reader.images();
#ifdef ORCHARD_BOARD_OWNER
    const bool images=result==Result::layoutOnly;
#endif
    if (result == Result::layoutOnly) result = reader.records();
#ifdef ORCHARD_BOARD_OWNER
    switch (result) {
    case Result::malformed: reason="image-chain"; break;
#ifdef ORCHARD_BOARD_SPAN
    case Result::wrongDevice: reason=reader.identity; break;
#else
    case Result::wrongDevice: reason="pci-identity"; break;
#endif
#ifdef ORCHARD_BOARD_MIRROR
    case Result::ambiguous: reason=images ? "duplicate-record" : reader.imageStage; break;
#else
    case Result::ambiguous: reason=images ? "duplicate-record" : "duplicate-image"; break;
#endif
    case Result::checksum: reason=images ? "bit-checksum" : "image-checksum"; break;
    case Result::missingBit: reason="bit-missing"; break;
    case Result::unsupportedBit: reason="bit-format"; break;
    case Result::initData: reason="init-regions"; break;
    case Result::falconTable: reason="falcon-table"; break;
    case Result::application: reason=reader.applicationStage; break;
    case Result::layoutOnly: reason=nullptr; break;
    }
#endif
#ifdef ORCHARD_BOARD_PROOF
    if (evidence && *evidence && result==Result::layoutOnly) {
        reason="extension-unverified";
#ifdef ORCHARD_BOARD_STEP
        if (reader.bankDevice && reader.layout.version==0x86066200 && reader.layout.oem==1)
            reason="extension-version-match";
#ifdef ORCHARD_BOARD_TRAILER
        // Keep the wrongDevice result and empty output. Only report
        // placement bounds for the complete, observed Bridge signature.
        if (sizing && fullWindow && reader.vendorTrailer && *evidence==0x1b909cu &&
            !reader.layout.primary.offset && reader.layout.extension.bytes) {
#ifdef ORCHARD_BOARD_SHAPE
            *sizing=survey::measure(reader.layout,reader.bankDevice);
            sizing->infoDevice=reader.infoDevice;
#else
            const bool pre=reader.layout.preos.code.bytes!=0;
            auto blocks=[&](bool both) {
                const auto b=devinit::placement::minimum(reader.layout,both);
                return (b.imem<<16)|b.dmem;
            };
            const TrailerSizing limits{blocks(false),pre ? blocks(true) : 0u};
            if (orchard_boot_blocks(limits.init,limits.combined,pre)) *sizing=limits;
#endif
        }
#endif
#endif
        return Result::wrongDevice;
    }
#endif
    if (result == Result::layoutOnly) output = reader.layout;
    return result;
}
#endif // ORCHARD_EFI_CACHE_SURVEY
}
}
