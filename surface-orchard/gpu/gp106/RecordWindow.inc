// SPDX-License-Identifier: MIT
// Read-only inputs from the exclusive board owner. No user pointers, register
// reads or I/O here. The four whole-file pins match check_gp106_tables.py.
namespace graphicsFiles {
// sw_nonctx.bin, 312 entries
constexpr uint8_t noncontext[32]={
    0x29,0xb2,0x24,0x45,0xed,0x53,0x6a,0x85,0x29,0x08,0xec,0x6f,0x16,0x00,0xfe,0x75,
    0x79,0x51,0xde,0x7d,0xd7,0xef,0xf7,0x3c,0x62,0x7f,0x61,0x46,0x39,0x54,0x31,0x72
};
// sw_ctx.bin, 518 entries
constexpr uint8_t context[32]={
    0xee,0xc9,0x7c,0x35,0xcc,0xf2,0xc6,0x61,0x25,0xc4,0x90,0xc1,0x2a,0x33,0xf7,0x3d,
    0x8a,0x44,0xfd,0x68,0x26,0xd0,0x83,0x10,0x0c,0x6e,0xf7,0xf1,0x1f,0x0e,0xd0,0xe6
};
// sw_bundle_init.bin, 960 entries
constexpr uint8_t bundle[32]={
    0x5f,0x54,0x38,0x72,0xe7,0x27,0x31,0xf1,0x64,0xe9,0xe9,0xf1,0xfc,0x19,0xfc,0x30,
    0xe7,0x3a,0x50,0x86,0x29,0xd2,0xc6,0xd0,0x72,0x4f,0xe6,0x24,0x7c,0x97,0x6c,0x50
};
// sw_method_init.bin, 1536 entries
constexpr uint8_t methods[32]={
    0x11,0x23,0x17,0x6e,0xc9,0x3d,0xf9,0x04,0x6b,0x3f,0xb5,0x07,0x11,0x41,0x23,0x54,
    0x24,0xc1,0x01,0xe4,0x05,0x29,0x4f,0x50,0x54,0x94,0xe0,0x0b,0xa9,0x25,0xa7,0x19
};

template<size_t N>
bool matches(const uint8_t (&bytes)[N],const uint8_t (&pin)[32]) {
    uint8_t digest[32];
#ifdef KERNEL
    static_assert(SHA256_DIGEST_LENGTH==sizeof(digest));
    SHA256_CTX ctx;
    SHA256_Init(&ctx);
    SHA256_Update(&ctx,bytes,N);
    SHA256_Final(digest,&ctx);
#else
    static_assert(CC_SHA256_DIGEST_LENGTH==sizeof(digest) && N<=UINT32_MAX);
    if (!CC_SHA256(bytes,N,digest)) return false;
#endif
    return !__builtin_memcmp(digest,pin,sizeof(digest));
}
}

bool CardOwner::checkPrograms() const {
    const auto &s=programs_;
    const auto &t=s.tables;
    Controllers c{};
    route::Routes r{};
    if (!controllers(s.first,s.second,c) || !routed(c,pins_.controllers) ||
        !route::decode(s.first,s.second,r) || r.capacity!=pins_.grant.channels ||
        r.graphics.number>=9 || r.graphics.list>=channel::fifo::lists ||
        top::enableMask(s.first.device,r.graphics.number)!=0x1000 ||
        !r.graphics.queueMask || (r.graphics.queueMask&~15u) ||
        pins_.grant.runQueue>=unsigned(__builtin_popcount(r.graphics.queueMask))) return false;
    const auto pinned=[](firmware::Bytes b,const auto &bytes,const auto &pin) {
        return b.p==bytes && b.size==sizeof(bytes) && graphicsFiles::matches(bytes,pin);
    };
    return pinned(t.noncontext,s.noncontext,graphicsFiles::noncontext) &&
        pinned(t.context,s.context,graphicsFiles::context) &&
        pinned(t.bundle,s.bundle,graphicsFiles::bundle) &&
        pinned(t.methods,s.methods,graphicsFiles::methods);
}

bool CardOwner::retainDecode() {
    UInt8 pos=0;
    if (powerCapability_ || !current() ||
        !pins_.device.pci.findPCICapability(kIOPCIPowerManagementCapability,&pos) ||
        pos<0x40 || pos>0xf8 || (pos&3) || !current()) return false;
    powerCapability_=pos;
    return decodeCurrent();
}

// A pinned CPU map can survive a device power transition or a changed
// PCI Command word. Check configuration space before using the BAR.
bool CardOwner::decodeCurrent() const {
    auto &d=pins_.device;
    const auto pos=powerCapability_;
    if (!pos || !current() || d.owner.getProvider()!=&d.pci || !d.pci.isOpen(&d.owner) ||
        d.pci.configRead8(pos)!=kIOPCIPowerManagementCapability || !current()) return false;
    const auto control=d.pci.configRead16(pos+4);
    if ((control&3) || !current() || d.pci.configRead16(kIOPCIConfigCommand)!=pins_.command ||
        !current() || d.pci.configRead32(kIOPCIConfigBaseAddress0)!=pins_.base) return false;
    return current() && d.owner.getProvider()==&d.pci && d.pci.isOpen(&d.owner);
}

bool CardOwner::capturePrograms() {
    const auto &p=pins_;
    const auto &t=p.tables;
    auto &s=programs_;
    const auto a=reinterpret_cast<const uint8_t *>(p.first);
    const auto b=reinterpret_cast<const uint8_t *>(p.second);
    if (reinterpret_cast<uintptr_t>(a)%alignof(route::Snapshot) ||
        reinterpret_cast<uintptr_t>(b)%alignof(route::Snapshot) ||
        t.noncontext.size!=sizeof(s.noncontext) || t.context.size!=sizeof(s.context) ||
        t.bundle.size!=sizeof(s.bundle) || t.methods.size!=sizeof(s.methods)) return false;
    const firmware::Bytes input[]={{a,sizeof(s.first)},{b,sizeof(s.second)},
        t.noncontext,t.context,t.bundle,t.methods};
    for (unsigned i=0;i<sizeof(input)/sizeof(*input);++i) {
        const auto x=input[i];
        if (!apart(x.p,x.size,this,sizeof(*this))) return false;
        for (unsigned j=0;j<i;++j)
            if (!apart(x.p,x.size,input[j].p,input[j].size)) return false;
    }
    if (!current()) return false;
    s.first=*p.first;
    s.second=*p.second;
    const auto copy=[](auto &out,firmware::Bytes source) -> firmware::Bytes {
        __builtin_memcpy(out,source.p,sizeof(out));
        return {out,sizeof(out)};
    };
    s.tables={copy(s.noncontext,t.noncontext),copy(s.context,t.context),
              copy(s.bundle,t.bundle),copy(s.methods,t.methods)};
    // Authenticate before decoding even one record. No address or value in
    // the operation transcript comes from the caller after this copy.
    return checkPrograms() && gr::program::encode(s.tables,s.plan) && current();
}

bool CardOwner::records(const Hold &h,const initial::Input &in,ContextRecords &out) {
    const auto &p=programs_;
    if (store_.pass!=Pass::installed || store_.channel!=&in.channel || store_.arena!=&in.arena ||
        !same(h) || !checkPrograms() || !gr::program::matches(p.tables,p.plan) || !same(h))
        return false;
    out={&p.first,&p.second,&p.tables,&p.plan};
    return true;
}
