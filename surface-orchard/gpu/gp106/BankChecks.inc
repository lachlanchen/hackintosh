// SPDX-License-Identifier: MIT
// Shared structural comparisons, not an alternate firmware loader. Include
// only after a complete directory walk with the matching Reader layout.
namespace {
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
#if defined(ORCHARD_EFI_PACKING) || defined(ORCHARD_COLD_SURFACE)
bool sameBiosData(Reader &r,bool &present) {
#else
bool sameBiosData(Reader &r) {
#endif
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
#if defined(ORCHARD_EFI_PACKING) || defined(ORCHARD_COLD_SURFACE)
    present=found;
#endif
    return true;
}

#ifdef ORCHARD_COMPARE_PACKING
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
#ifdef ORCHARD_COMPARE_PACKING
        if (infoProduct && t[0]=='i') {
            if (t[1]!=2 || le16(t+2)<0x19) return false;
            *infoProduct=le16(data+off+0x17);
            continue;
        }
#endif
        if (t[0]=='i' && t[1]==2 && le16(t+2)>=0x19 && le16(data+off+0x17)!=0x1c20)
            return false;
    }
    // The nested Surface chain has no address correction: the unadjusted
    // lookup is exactly the successful one. Never relax the EFI-first path.
#if defined(ORCHARD_EFI_CACHE_SURVEY) && defined(ORCHARD_HOST_PREOS)
    const bool direct=r.nested && bias==0;
#elif defined(ORCHARD_GP106_NESTED)
    if (!r.reviewed || bias) return false;
    constexpr bool direct=true;
#else
    constexpr bool direct=false;
#endif
    if (!direct && l.directory.offset>=limit && data[l.directory.offset-bias]==1) return false;
    const Application *apps[]={&l.devinit,&l.preos};
    for (const auto *a:apps) {
        if (!a->boot.bytes) continue;
        const auto desc=a->boot.offset-48;
        if (!direct && desc>=limit && !fallsBack(data+desc-bias)) return false;
    }
    // The optional PRE_OS app table must not redirect the DEVINIT data
    // destinations that the primary app already supplied.
    const auto &a=l.preos;
    if (a.data.bytes) {
        const auto *hdr=data+a.data.offset+a.args;
        // nvgpu ignores a non-v1 interface header. Compare DEVINIT only
        // in that case, and report the missing PRE_OS evidence separately.
        if (direct && hdr[0]!=1) return true;
        if (hdr[0]!=1 || hdr[1]!=4 || hdr[2]!=8 || 4u+8u*hdr[3]>a.data.bytes-a.args)
            return false;
        for (unsigned i=0;i<hdr[3];++i)
            if (le32(hdr+4+8*i)==1) return false;
    }
    return true;
}
}

#ifdef ORCHARD_COMPARE_PACKING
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
#if !defined(ORCHARD_EFI_PACKING) || defined(ORCHARD_HOST_PREOS)
    // PRE_OS may live in an extension, not the primary. The GP106 word
    // reader rounds up inside its source; our data port pads with zeros.
    // Do not count bytes outside this v1 descriptor as its own padding.
    const auto &p=l.preos;
    if (p.data.bytes) {
        const uint32_t stored=le32(r.file.p+p.boot.offset-48);
        const uint32_t end=p.data.offset+p.data.bytes, rounded=(end+3u)&~3u;
        if ((p.data.offset&3u) || rounded>p.boot.offset+stored) flags|=preosWord;
        else for (uint32_t i=end;i<rounded;++i)
            if (r.file.p[i]) flags|=preosWord;
    }
#endif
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

#if defined(ORCHARD_HOST_PREOS) && defined(ORCHARD_EFI_CACHE_SURVEY)
// The staged program is a contiguous prefix followed by zeroes. Independently
// walk that prefix and the initial data area while consuming the replay's two
// instruction modes and tags. PRE_OS can use only part of the shared
// capacity and can start at a nonzero tag. No register access or execution.
static void compareSurfaceProgram(const Reader &r,const Application &a,uint32_t estimate,
                                  CacheGeometry::ProgramReview &out) {
    using devinit::Step;
    if (!estimate || !a.boot.bytes || (a.data.bytes&3u)) return;
    const devinit::placement::Limits limits{(estimate>>16)*256,(estimate&65535)*256};
    if (a.imem>=limits.instructions || a.dmem>=limits.data) return;
    const auto bytes=a.boot.bytes+a.code.bytes;
    uint32_t code=0,data=0,tags=0,phase=0;
    auto compare=[&](Step op,uint32_t v) {
        switch (op) {
        case Step::instructionMode:
            if (!phase && v==(0x01000000u|a.imem)) { phase=1; return true; }
            if (phase!=1 || code!=a.boot.bytes || v!=(0x11000000u|(a.imem+code))) return false;
            phase=2;
            return true;
        case Step::tag:
            if (!phase || phase>2 || code!=tags*256 || v!=a.imem/256+tags) return false;
            ++tags;
            return true;
        case Step::instruction:
            if (!phase || phase>2 || code>=tags*256 || code>=limits.instructions-a.imem ||
                (phase==1)!=(code<a.boot.bytes)) return false;
            for (unsigned j=0;j<4;++j)
                if (uint8_t(v>>(8*j))!=(code+j<bytes ? r.file.p[a.boot.offset+code+j] : 0)) return false;
            code+=4;
            return true;
        case Step::dataMode:
            if (phase!=2 || code!=tags*256 || code!=((bytes+255u)&~255u) ||
                v!=(0x01000000u|a.dmem)) return false;
            phase=3;
            return true;
        case Step::data:
            if (phase!=3 || data>=a.data.bytes || data>=limits.data-a.dmem ||
                !r.file.is(a.data.offset+data,v)) return false;
            data+=4;
            return true;
        default: return false;
        }
    };
    if (!devinit::programWords(r.file,a,limits,compare) || phase!=3 || data!=a.data.bytes) return;
    out.tags=tags;
    out.instructionWords=code/4;
    out.zeroWords=(code-bytes)/4;
    out.dataWords=data/4;
}

// GP106 direct writes read the rest of the last *source* word.  The
// staged packer copies the full distance to the script destination as
// table bytes, then zero-pads the script.  Neither is the BIT length.
static CacheGeometry::WordReview compareSurfaceWords(const Reader &r,uint32_t conflicts,uint32_t estimate) {
    CacheGeometry::WordReview out{};
    const auto &l=r.layout;
    const auto &a=l.devinit;
    if (!r.nested || !l.primary.bytes || l.primary.offset || !r.file.has(0,l.primary.bytes)) return out;
    // Nouveau follows the first entry pointer, unlike the ID-based parsers.
    out.firstDevinit=le32(r.file.p+a.data.offset+a.args+4)==1;
    if (!out.firstDevinit || (conflicts&~(tableTail|scriptTail|tableSpan|preosWord)) ||
        a.data.bytes!=l.tableBase || l.scriptBase<l.tableBase) return out;

    const auto tableWords=(l.tables.bytes+3u)&~3u, scriptWords=(l.scripts.bytes+3u)&~3u;
    const uint32_t span=l.scriptBase-l.tableBase;
    // Require every source byte, including *borrowed* tail bytes, to
    // remain inside the same checksummed primary. Never follow these
    // into E0, even if the complete ROM file happens to be long enough.
    if (span<tableWords || l.tables.offset>=l.primary.bytes || span>l.primary.bytes-l.tables.offset ||
        l.scripts.offset>=l.primary.bytes || scriptWords>l.primary.bytes-l.scripts.offset) return out;

    auto count=[&](uint32_t start,uint32_t length) {
        CacheGeometry::WordReview::Extra result{length};
        for (uint32_t j=0;j<length;++j) result.nonzero+=r.file.p[start+j]!=0;
        // reserved[] contains disjoint spans already consumed by this
        // reader. Unclaimed bytes are not evidence of safe padding.
        for (unsigned i=0;i<r.count;++i) {
            const Extent e=r.reserved[i];
            const auto lo=start>e.offset ? start : e.offset;
            const auto hi=start+length<e.offset+e.bytes ? start+length : e.offset+e.bytes;
            if (hi>lo) result.claimed+=hi-lo;
        }
        // Also account for tokens not interpreted by the boot reader.
        // Compare the declared ranges only, without chasing any pointers.
        const auto *bit=r.file.p+l.bit.offset;
        for (unsigned i=0;length && i<bit[10];++i) {
            const auto *t=bit+12+6*i;
            const uint32_t bytes=le16(t+2), offset=le16(t+4);
            if (bytes && offset<start+length && start<offset+bytes) result.overlapsToken=true;
        }
        return result;
    };
    out.table=count(l.tables.offset+l.tables.bytes,tableWords-l.tables.bytes);
    out.script=count(l.scripts.offset+l.scripts.bytes,scriptWords-l.scripts.bytes);
    out.stagedOnly=count(l.tables.offset+tableWords,span-tableWords);
    out.trailingZeros=((l.scriptBase+scriptWords+255u)&~255u)-(l.scriptBase+scriptWords);
    out.available=true;
    if (!a.imem && !a.dmem) compareSurfaceProgram(r,a,estimate,out);
    if (!out.table.claimed && !out.script.claimed && !out.table.overlapsToken && !out.script.overlapsToken) {
        // No device callback or output buffer. Compare with a separate
        // byte walk at the rounded minimum, not a claim about live HWCFG.
        uint32_t count=0;
        const auto capacity=l.scriptBase+scriptWords+out.trailingZeros;
        const bool complete=devinit::directWords(r.file,l,capacity,[&](uint32_t dst,uint32_t value) {
            const auto offset=dst<l.scriptBase ? l.tables.offset+(dst-l.tableBase) :
                                               l.scripts.offset+(dst-l.scriptBase);
            for (unsigned j=0;j<4;++j)
                if (uint8_t(value>>(8*j))!=r.file.p[offset+j]) return false;
            ++count;
            return true;
        });
        if (complete && count==(tableWords+scriptWords)/4) out.directCount=count;
    }
    return out;
}
#endif
#endif
