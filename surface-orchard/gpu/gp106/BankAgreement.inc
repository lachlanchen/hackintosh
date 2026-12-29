// SPDX-License-Identifier: MIT
// Included by Vbios.cpp only in the separate cold worker and reference test.
#ifdef ORCHARD_COLD_BANK
static Result inspectStandard(Bytes,Layout &);
#endif
namespace {
bool matchesReference(Bytes input,const BankReference &pin) {
    if (!input.p || input.size!=0x90000 ||
        reinterpret_cast<uintptr_t>(input.p)>UINTPTR_MAX-input.size ||
        (pin.span!=0x80000 && pin.span!=0x90000) ||
        !pin.banks || pin.banks>5 || !pin.extension ||
        pin.extension==0x1c20 || pin.extension==0xffff) return false;
    uint8_t digest[32]{};
#ifdef KERNEL
    SHA256_CTX ctx;
    static_assert(sizeof(digest)==SHA256_DIGEST_LENGTH);
    SHA256_Init(&ctx);
    SHA256_Update(&ctx,input.p,pin.span);
    SHA256_Final(digest,&ctx);
#else
    static_assert(sizeof(digest)==CC_SHA256_DIGEST_LENGTH);
    if (!CC_SHA256(input.p,pin.span,digest)) return false;
#endif
    if (__builtin_memcmp(digest,pin.digest,sizeof(digest))) return false;
    return pin.span==input.size || !__builtin_memcmp(input.p,input.p+pin.span,input.size-pin.span);
}

#ifndef ORCHARD_GP106_NESTED
// This is deliberately narrower than the diagnostic walker. Require one
// PCIR primary, one EFI image, the reviewed number of homogeneous NVIDIA
// E0 banks and one terminal NVIDIA image with device 0. Only E0[0] can be
// used for addressing. No table may concatenate different PCI images.
Result bankImages(Reader &r,const BankReference &pin) {
    const auto f=r.file;
    uint32_t start=0;
    for (unsigned i=0;i<3u+pin.banks;++i) {
        const bool terminal=i==2u+pin.banks;
        const uint8_t type=!i ? 0 : i==1 ? 3 : terminal ? 0x70 : 0xe0;
        if (!f.has(start,512)) return Result::malformed;
        const uint8_t *h=f.p+start;
        const uint32_t pcir=le16(h+24);
        if (le16(h)!=(i<2 ? 0xaa55 : 0x4e56) || pcir<26 ||
            !f.has(start+pcir,24)) return Result::malformed;
        const auto *d=h+pcir;
        const uint32_t length=le16(d+16)*512u;
        const uint32_t hdr=le16(d+10);
        uint32_t end=pcir+hdr;
        if (!length || !f.has(start,length) || hdr<24 || end>length ||
            d[20]!=type || (d[21]!=(terminal ? 0x80 : 0) && !(i==1 && d[21]==0x80)))
            return Result::malformed;
        const uint32_t ext=(end+15u)&~15u;
        if (!terminal && ext<length && f.is(start+ext,0x4544504e)) {
            // Both references must step to the same next image. Only
            // EFI can supply nvgpu's fallback bias for a logical pointer.
            if (ext+12>length || le16(h+ext+8)*512u!=length || h[ext+10])
                return Result::ambiguous;
            end=ext+12;
        } else if (i==1) return Result::malformed;
        if (!r.claim({start,end})) return Result::malformed;
        if (!i) {
            if (le32(d)!=0x52494350 || le32(d+4)!=0x1c2010de || d[15]!=3)
                return Result::wrongDevice;
            if (!sumZero(h,length)) return Result::checksum;
            r.layout.primary={0,length};
        } else if (i==1) {
            if (!efiDevice(h,d,length,end,length)) return Result::wrongDevice;
        } else {
            if (le32(d)!=0x5344504e || le16(d+4)!=0x10de ||
                le16(d+6)!=(terminal ? 0 : pin.extension) || d[13] || d[14] || d[15])
                return Result::wrongDevice;
            if (i==2) r.layout.extension={start,length};
        }
        ++r.layout.images;
        start+=length;
    }
    return Result::layoutOnly;
}
#endif

}
#include "BankChecks.inc"

#ifdef ORCHARD_GP106_NESTED
#include "NestedBank.inc"
#else
#if defined(ORCHARD_BANK_REPLAY) && defined(ORCHARD_DMEM_WORDS)

static Result readBank(Bytes input,const BankReference &pin,Layout &out,SurfaceMinimum *summary) {
#else
#ifdef ORCHARD_COLD_BANK
static
#endif
Result reviewBank(Bytes input,const BankReference &pin,Layout &out) {
#endif
    out={};
    if (!matchesReference(input,pin)) return Result::wrongDevice;
    const Bytes bank{input.p,pin.span};
    // A mirrored tail cannot complete a partial primary or hide a
    // second candidate. nvgpu scans for BIT across the entire image.
    for (uint32_t i=512;i<bank.size;i+=512) {
        if (le16(bank.p+i)!=0xaa55) continue;
        const uint32_t ptr=i+le16(bank.p+i+24);
        if (!bank.has(ptr,24) || (bank.is(ptr,0x52494350) && !bank.p[ptr+20]))
            return Result::ambiguous;
    }
    Reader r{bank,{},{},0};
    r.reviewed=true;
    const auto chain=bankImages(r,pin);
    if (chain!=Result::layoutOnly) return chain;
    for (uint32_t i=r.layout.primary.bytes-5;i+6<=bank.size;++i)
        if (le16(bank.p+i)==0xb8ff && bank.is(i+2,0x00544942)) return Result::ambiguous;
    const auto records=r.records();
    if (records!=Result::layoutOnly) return records;
    if (r.layout.version!=0x86066200 || r.layout.oem!=1) return Result::wrongDevice;
#ifdef ORCHARD_COLD_SURFACE
    // The primary 1C20 was mandatory in bankImages(). BIT i v2 + 0x17
    // can explicitly be zero on this board. A missing field is different.
    const auto &l=r.layout;
    bool biosData=false;
    uint32_t product=UINT32_MAX;
    if (pin.extension!=0x1c00 || !sameBiosData(r,biosData) || !biosData ||
        !samePointers(r,&product) || product || l.tables.bytes%4!=2 ||
        l.scripts.bytes%4!=1) return Result::ambiguous;
    // The historical bounds are a cross-check, not the installed
    // capacity. The job must separately observe adequate free memory.
    const auto init=devinit::placement::minimum(l,false);
    const auto full=devinit::placement::minimum(l,l.preos.boot.bytes!=0);
    if (init.imem!=63 || init.dmem!=89 || full.imem!=63 || full.dmem!=89 ||
        packingConflicts(r)) return Result::ambiguous;
#else
    if (!sameBiosData(r)) return Result::ambiguous;
    // A successful comparison still yields a refusal and no layout.
#if defined(ORCHARD_BANK_REPLAY) && defined(ORCHARD_DMEM_WORDS)
    if (summary) {
        uint32_t product=UINT32_MAX;
        const auto &l=r.layout;
        Layout ordinary{};
        if (pin.extension==0x1c00 && samePointers(r,&product) && !product &&
            l.tables.bytes%4==2 && l.scripts.bytes%4==1 &&
            inspect(bank,ordinary)==Result::wrongDevice) {
            const bool preos=l.preos.boot.bytes!=0;
            const auto blocks=devinit::placement::minimum(l,preos);
            if (blocks.imem && blocks.dmem)
                *summary={blocks.imem,blocks.dmem,uint32_t(preos),packingConflicts(r)};
        }
        return Result::ambiguous;
    }
#endif
    if (!samePointers(r)) return Result::ambiguous;
#endif
#ifdef ORCHARD_COLD_BANK
    Layout ordinary{};
    if (inspectStandard(bank,ordinary)!=Result::wrongDevice) return Result::ambiguous;
#endif
    out=r.layout;
    return Result::layoutOnly;
}

#if defined(ORCHARD_COLD_SURFACE) && !defined(KERNEL)
bool surfaceFixtureAgrees(Bytes input,const BankReference &pin) {
    Layout l{};
    return reviewBank(input,pin,l)==Result::layoutOnly;
}
#endif

#if defined(ORCHARD_BANK_REPLAY) && defined(ORCHARD_DMEM_WORDS)
Result reviewBank(Bytes input,const BankReference &pin,Layout &out) {
    return readBank(input,pin,out,nullptr);
}

bool compareSurfaceBank(Bytes input,const BankReference &pin,SurfaceMinimum &out) {
    out={};
    Layout empty{};
    return readBank(input,pin,empty,&out)==Result::ambiguous && out.imem && out.dmem;
}
#endif
#endif // ORCHARD_GP106_NESTED
