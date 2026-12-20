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

// nvgpu tries the unadjusted descriptor first. Only accept correction
// when that attempt must fail before interpreting any application data.
bool fallsBack(const uint8_t *direct) {
    const auto first=le32(direct);
    if (!(first&1)) return first!=le32(direct+4);
    const auto version=uint8_t(first>>8);
    return version!=1 && version!=2;
}

// nvgpu reads a fixed 22-byte BIOSDATA ('B') record directly, whereas
// Nouveau and this reader use the information ('i') token. Do not count
// a second version unless the whole direct record is distinct and local.
bool sameBiosData(Reader &r) {
    const auto &l=r.layout;
    const auto *bit=r.file.p+l.bit.offset;
    bool found=false;
    for (unsigned i=0;i<bit[10];++i) {
        const auto *token=bit+12+6*i;
        if (token[0]!='B') continue;
        const Extent e{le16(token+4),le16(token+2)};
        if (found || (token[1]!=1 && token[1]!=2) || e.bytes<22 ||
            e.offset>=l.primary.bytes || e.bytes>l.primary.bytes-e.offset || !r.claim(e))
            return false;
        const auto *record=r.file.p+e.offset;
        if (le32(record)!=l.version || record[4]!=l.oem) return false;
        found=true;
    }
    return true;
}

#if defined(ORCHARD_BANK_REPLAY) && defined(ORCHARD_DMEM_WORDS)
bool samePointers(const Reader &r,uint32_t *infoProduct=nullptr) {
#else
bool samePointers(const Reader &r) {
#endif
    const auto &l=r.layout;
    const auto *data=r.file.p;
    const uint32_t limit=l.primary.bytes, bias=l.extension.offset-limit;
    if (l.tables.offset>=limit || l.scripts.offset>=limit) return false;
    for (unsigned i=0;i<data[l.bit.offset+10];++i) {
        const auto *t=data+l.bit.offset+12+6*i;
        if (t[0]!='I' && t[0]!='p' && t[0]!='i') continue;
        const uint32_t off=le16(t+4);
        if (off>=limit) return false;
#if defined(ORCHARD_BANK_REPLAY) && defined(ORCHARD_DMEM_WORDS)
        if (infoProduct && t[0]=='i') {
            if (t[1]!=2 || le16(t+2)<0x19) return false;
            *infoProduct=le16(data+off+0x17);
            continue;
        }
#endif
        if (t[0]=='i' && t[1]==2 && le16(t+2)>=0x19 && le16(data+off+0x17)!=0x1c20)
            return false;
    }
    if (l.directory.offset>=limit && data[l.directory.offset-bias]==1) return false;
    const Application *apps[]={&l.devinit,&l.preos};
    for (const auto *a:apps) {
        if (!a->boot.bytes) continue;
        const auto desc=a->boot.offset-48;
        if (desc>=limit && !fallsBack(data+desc-bias)) return false;
    }
    // The optional PRE_OS app table must not redirect the DEVINIT data
    // destinations that the primary app already supplied.
    const auto &a=l.preos;
    if (a.data.bytes) {
        const auto *hdr=data+a.data.offset+a.args;
        if (hdr[0]!=1 || hdr[1]!=4 || hdr[2]!=8 || 4u+8u*hdr[3]>a.data.bytes-a.args)
            return false;
        for (unsigned i=0;i<hdr[3];++i)
            if (le32(hdr+4+8*i)==1) return false;
    }
    return true;
}
}

#if defined(ORCHARD_BANK_REPLAY) && defined(ORCHARD_DMEM_WORDS)
// Only called after samePointers(), a complete DEVINIT interface parse and
// bounded placement. Neither upstream driver is linked into this reader.
static uint32_t packingConflicts(const Reader &r) {
    const auto &l=r.layout;
    const auto &a=l.devinit;
    const auto *data=r.file.p+a.data.offset;
    const auto *apps=data+a.args;
    uint32_t flags=0;
    // GP106's word port rounds up. Check adjacent bytes only in the same
    // verified primary; the Orchard recorder never uploads these bytes.
    auto cleanTail=[&](Extent e) {
        const uint32_t end=e.offset+e.bytes, rounded=(end+3u)&~3u;
        if ((e.offset&3u) || rounded>l.primary.bytes) return false;
        for (uint32_t j=end;j<rounded;++j) if (r.file.p[j]) return false;
        return true;
    };
    if (!cleanTail(l.tables)) flags|=tableTail;
    if (!cleanTail(l.scripts)) flags|=scriptTail;
    if ((a.data.offset|a.data.bytes)&3u) flags|=dataOrigin;
    bool status=false;
    for (unsigned i=0;i<apps[3];++i) {
        const uint32_t id=le32(apps+4+8*i), offset=le32(apps+8+8*i);
        if (id==1) {
            if (le32(data+offset+12)!=l.tables.offset || le32(data+offset+20)!=l.scripts.offset)
                flags|=sourcePointers;
        } else if (id==3) {
            // The comparison packer clears a word at status + 8, not
            // status itself. Never follow a short, repeated or aliased slot.
            const uint32_t info=le32(apps+(le32(apps+4)==1 ? 8 : 16));
            if (status || (offset&3) || offset>a.data.bytes || a.data.bytes-offset<12 ||
                (offset<a.args+4+8u*apps[3] && a.args<offset+12) ||
                (offset<info+le16(data+info+2) && info<offset+12) ||
                le32(data+offset+8)) flags|=bootStatus;
            status=true;
        }
    }
    // nvdriver e4159100 transfers a rounded sum of lengths, not the full
    // scratch allocation. Check the last addressed byte independently.
    auto up=[](uint32_t n) { return (n+255u)&~255u; };
    const uint32_t code=up(a.boot.bytes+a.code.bytes);
    if (a.imem || code>=65536u) flags|=codeTransfer;
    if (l.scriptBase<l.tableBase) return flags|tableSpan|dataTransfer;
    // A staged transfer also clears the gap before the first table.
    // Direct writes stop at the last word, even when both spans fit.
    if (((a.data.bytes+3u)&~3u)<l.tableBase) flags|=dataGap;
    const uint32_t span=l.scriptBase-l.tableBase;
    if (span!=((l.tables.bytes+3u)&~3u)) flags|=tableSpan;
    const uint32_t bytes=up(a.data.bytes+span+l.scripts.bytes);
    if (bytes>=65536u || l.scriptBase+l.scripts.bytes>bytes) flags|=dataTransfer;
    return flags;
}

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
#ifdef ORCHARD_COLD_BANK
    Layout ordinary{};
    if (inspectStandard(bank,ordinary)!=Result::wrongDevice) return Result::ambiguous;
#endif
    out=r.layout;
    return Result::layoutOnly;
}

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
