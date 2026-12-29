// SPDX-License-Identifier: MIT
// GP106M: public PCI spans and private NVIDIA images are two different
// walks. Only the first E0 may supply records; EFI follows the entire chain.
namespace {
constexpr uint32_t nestedBytes=0x80000, mirrorBytes=0x10000;

Result nestedImages(Reader &r) {
    const Bytes f=r.file;
    if (f.size!=nestedBytes || !f.p) return Result::malformed;
    uint32_t outer=0, start=0;
    for (unsigned index=0;index!=4;++index) {
        if (!f.has(start,512)) return Result::malformed;
        const auto *h=f.p+start;
        const uint32_t off=le16(h+24);
        const uint32_t header=index ? 24 : 28;
        if (off<26 || !f.has(start+off,header) || le16(h)!=(index ? 0x4e56 : 0xaa55))
            return Result::malformed;
        const auto *d=h+off;
        const uint32_t end=off+header, ext=(end+15u)&~15u;
        const uint32_t advertised=le16(d+16)*512u;
        if (le16(d+10)!=header || d[21] || !advertised || !f.has(start,advertised) || end>advertised)
            return Result::malformed;
        uint32_t length=advertised;
        if (!index) {
            if (le32(d)!=0x52494350 || le32(d+4)!=0x1c2010de || d[12]!=3 ||
                d[13] || d[14]!=2 || d[15]!=3 || d[20]) return Result::wrongDevice;
            outer=advertised;
            if (ext+20>outer || !trailingEfi(f,outer)) return Result::malformed;
            length=le16(h+ext+8)*512u;
            const uint32_t list=off+le16(d+8);
            if (!length || length>=outer || !privateSpan(f,0,length,ext) ||
                list<ext+20 || (list&1) || list+2>length || le16(h+list) ||
                !r.claim({0,ext+20}) || !r.claim({list,2})) return Result::malformed;
            r.layout.primary={0,length};
        } else {
            const bool last=index==3;
            if (le32(d)!=0x5344504e || le16(d+4)!=0x10de || le16(d+6)!=(last ? 0 : 0x1c00) ||
                le16(d+8) || d[12] || d[13] || d[14] || d[15] || d[20]!=(last ? 0x70 : 0xe0))
                return Result::wrongDevice;
            if (start+length>outer || last!=(start+length==outer) ||
                (last ? f.is(start+ext,0x4544504e) : !privateSpan(f,start,length,start+ext)) ||
                !r.claim({start,last ? end : ext+20})) return Result::malformed;
            if (index==1) r.layout.extension={start,length};
        }
        if (!sumZero(h,length)) return Result::checksum;
        ++r.layout.images;
        start+=length;
    }
    // Do not permit another candidate, even in unused space following EFI.
    for (uint32_t i=512;i<f.size;i+=512)
        if (i!=outer && le16(f.p+i)==0xaa55) return Result::ambiguous;
    for (uint32_t i=r.layout.primary.bytes-5;i+6<=f.size;++i)
        if (le16(f.p+i)==0xb8ff && f.is(i+2,0x00544942)) return Result::ambiguous;
    return Result::layoutOnly;
}

// Direct loads consume the final source word. Do not follow that word
// into a header, another table, a declared BIT token, or the next image.
bool nestedTail(Reader &r,Extent extent) {
    const uint32_t n=(-extent.bytes)&3u;
    const uint32_t first=extent.offset+extent.bytes;
    if (!n || first+n>r.layout.primary.bytes || !r.claim({first,n})) return false;
    const auto *bit=r.file.p+r.layout.bit.offset;
    for (unsigned i=0;i<bit[10];++i) {
        const auto *token=bit+12+6*i;
        const uint32_t count=le16(token+2), offset=le16(token+4);
        if (count && first<offset+count && offset<first+n) return false;
    }
    return true;
}

Result nestedRecords(Bytes input,Layout &out) {
    if (!input.p || input.size!=nestedBytes+mirrorBytes ||
        reinterpret_cast<uintptr_t>(input.p)>UINTPTR_MAX-input.size ||
        __builtin_memcmp(input.p,input.p+nestedBytes,mirrorBytes) ||
        !__builtin_memcmp(input.p,input.p+nestedBytes/2,nestedBytes/2)) return Result::malformed;
    const Bytes bank{input.p,nestedBytes};
    Reader r{bank,{},{},0};
    r.reviewed=true;
    const Result images=nestedImages(r);
    if (images!=Result::layoutOnly) return images;
    const Result records=r.records();
    if (records!=Result::layoutOnly) return records;
    const auto &l=r.layout;
    const auto &a=l.devinit;
    bool biosData=false;
    uint32_t product=UINT32_MAX;
    if (l.version!=0x86066200 || l.oem!=1 || !sameBiosData(r,biosData) || !biosData ||
        !samePointers(r,&product) || product || !l.preos.data.bytes ||
        bank.p[l.preos.data.offset+l.preos.args]==1 ||
        a.imem || a.dmem || a.data.bytes!=1296 || a.data.bytes!=l.tableBase ||
        l.tables.bytes!=1458 || l.scripts.bytes!=19925 ||
        l.scriptBase!=l.tableBase+((l.tables.bytes+3u)&~3u)+60 ||
        !nestedTail(r,l.tables) || !nestedTail(r,l.scripts)) return Result::ambiguous;
    const auto init=devinit::placement::minimum(l,false);
    const auto combined=devinit::placement::minimum(l,true);
    const uint32_t end=l.scriptBase+((l.scripts.bytes+3u)&~3u);
    if (init.imem!=63 || init.dmem!=89 || combined.imem!=63 || combined.dmem!=89 ||
        end+40!=init.dmem*256 || packingConflicts(r)!=(tableTail|scriptTail|tableSpan))
        return Result::ambiguous;
    Layout ordinary{};
    if (inspectStandard(bank,ordinary)!=Result::wrongDevice) return Result::ambiguous;
    out=l;
    return Result::layoutOnly;
}
}

static Result reviewBank(Bytes input,const BankReference &pin,Layout &out) {
    out={};
    if (pin.extension!=0x1c00 || pin.banks!=2 || !matchesReference(input,pin))
        return Result::wrongDevice;
    return nestedRecords(input,out);
}

#ifndef KERNEL
bool nestedFixtureAgrees(Bytes input,const BankReference &pin) {
    Layout l{};
    return reviewBank(input,pin,l)==Result::layoutOnly;
}

bool nestedSurvey(Bytes input,NestedCounts &counts) {
    counts={};
    Layout l{};
    if (nestedRecords(input,l)!=Result::layoutOnly) return false;
    const auto blocks=devinit::placement::minimum(l,false);
    const auto tables=(l.tables.bytes+3u)/4u, scripts=(l.scripts.bytes+3u)/4u;
    counts={blocks.imem,l.devinit.data.bytes/4u,tables,scripts,
            l.scriptBase-l.tableBase-4*tables,blocks.dmem*256-l.scriptBase-4*scripts};
    return true;
}
#endif
