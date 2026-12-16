// SPDX-License-Identifier: MIT
#include "AcrSpace.hpp"

namespace orchard::pascal::frame::acr {
namespace {
// Leave unmapped pages on either side of both images. They share one
// small-page table, but neither uses the large-page descriptor.
constexpr firmware::BootstrapMapping images{0x5c60005000ULL,0x5c60011000ULL};
constexpr uint64_t validHost=1|(2u<<1)|(1u<<3)|(1u<<5)|(1u<<6);
static_assert(images.loadVA+6*page<=images.unloadVA && images.unloadVA<vaLimit-page &&
              images.loadVA>>21==images.unloadVA>>21 && !(images.loadVA%page) &&
              !(images.unloadVA%page));

template<class A,class B>
bool apart(const A &a,const B &b) {
    const auto x=reinterpret_cast<uintptr_t>(&a),y=reinterpret_cast<uintptr_t>(&b);
    return x<y ? y-x>=sizeof(a) : x-y>=sizeof(b);
}

uint64_t read64(const uint8_t *p) {
    uint64_t word=0;
    for (unsigned i=0;i<8;++i) word|=uint64_t(p[i])<<(8*i);
    return word;
}

uint64_t address(const Backing &b,unsigned n) {
    return n<5 ? b.load[n] : b.unload;
}

bool hostPage(uint64_t value) {
    return value && value<(uint64_t(1)<<vm::dmaBits) && value%page==0;
}

bool valid(const Backing &b) {
    if (!b.generation || !b.ticket || !b.domain) return false;
    for (unsigned i=0;i<6;++i) {
        if (!hostPage(address(b,i))) return false;
        for (unsigned j=0;j<i;++j)
            if (address(b,j)==address(b,i)) return false;
    }
    return true;
}

bool separate(const Backing &b,const channel::Mappings &m) {
    for (unsigned i=0;i<=vm::pages;++i) {
        const auto dma=i==vm::pages ? m.fifoIOVA : m.training[i];
        if (!hostPage(dma)) return false;
        for (unsigned j=0;j<i;++j) if (m.training[j]==dma) return false;
        for (unsigned j=0;j<6;++j) if (address(b,j)==dma) return false;
    }
    return true;
}
}

bool Space::fail() {
    arena_.invalidate();
    phase_=Phase::failed;
    staging_=0;
    transport_.cancel();
    session_.cancel();
    return false;
}

void Space::cancel() { fail(); }

bool Space::same(const Backing &b) const {
    if (b.generation!=pages_.generation || b.domain!=pages_.domain ||
        b.ticket!=pages_.ticket || b.unload!=pages_.unload) return false;
    for (unsigned i=0;i<5;++i) if (b.load[i]!=pages_.load[i]) return false;
    return true;
}

bool Space::prepare(Sample a,Sample b,Grant g,const Backing &pages,Layout &out,Mirror &mirror) {
    Capacity cap{};
    if (phase_!=Phase::idle || !valid(pages) || pages.generation!=g.generation ||
        !apart(*this,mirror) || !apart(*this,out) || !apart(pages,mirror) ||
        !apart(pages,out) || !apart(mirror,out) || !capacity(a,b,cap) ||
        g.extent.bytes<=sizeof(mirror) || g.extent.offset<cap.interior.offset ||
        g.extent.offset>=cap.interior.offset+cap.interior.bytes ||
        g.extent.bytes>cap.interior.offset+cap.interior.bytes-g.extent.offset) return fail();
    // Reserve from the high end before the bank or graphics allocations.
    g.extent.bytes-=sizeof(mirror);
    const uint64_t record=g.extent.offset+g.extent.bytes,root=record+page;
    if (!arena_.begin(a,b,g,layout_.banks)) return fail();
    layout_.instance={record,page};
    layout_.tables={root,sizeof(mirror.tables)};
    layout_.images=images;
    pages_=pages;
    grant_=g;
    staging_=reinterpret_cast<uintptr_t>(&mirror);

    __builtin_memset(&mirror,0,sizeof(mirror));
    put64(mirror.instance+0x200,root|0xc00);
    put64(mirror.instance+0x208,vaLimit-1);
    auto child=[&](unsigned parent,unsigned offset) {
        put64(mirror.tables+parent*page+offset,((root+(parent+1)*page)>>4)|2);
    };
    child(0,0);
    child(1,(images.loadVA>>38 & 511)*8);
    child(2,(images.loadVA>>29 & 511)*8);
    child(3,(images.loadVA>>21 & 255)*16+8);
    for (unsigned i=0;i<6;++i) {
        const auto va=i==5 ? images.unloadVA : images.loadVA+i*page;
        put64(mirror.tables+4*page+(va>>12 & 511)*8,(address(pages,i)>>4)|validHost);
    }
    phase_=Phase::prepared;
    out=layout_;
    return true;
}

bool Space::inspect(const Backing &pages,const Mirror &image) const {
    if (phase_!=Phase::prepared || !same(pages) || !apart(*this,image)) return false;
    const auto root=layout_.tables.offset;
    for (unsigned i=0;i<page;i+=8) {
        const auto wanted=i==0x200 ? root|0xc00 : i==0x208 ? vaLimit-1 : 0;
        if (read64(image.instance+i)!=wanted) return false;
    }
    // The walk uses only host-array offsets, never a pointer supplied by
    // a descriptor. Check every hole as well as the six reachable leaves.
    for (unsigned n=0;n<6;++n) {
        const auto va=n==5 ? images.unloadVA : images.loadVA+n*page;
        const unsigned indices[]={unsigned(va>>47 & 3),unsigned(va>>38 & 511),
                                  unsigned(va>>29 & 511),unsigned(va>>21 & 255)*2+1};
        for (unsigned j=0;j<4;++j) {
            const auto pde=read64(image.tables+j*page+indices[j]*8);
            if ((pde&255)!=2 || pde>>8!=root/page+j+1) return false;
        }
        const auto pte=read64(image.tables+4*page+(va>>12 & 511)*8);
        if ((pte&255)!=validHost || pte>>8!=address(pages,n)/page) return false;
    }
    unsigned entries=0;
    for (unsigned i=0;i<sizeof(image.tables);i+=8) entries+=read64(image.tables+i)!=0;
    return entries==10;
}

bool Space::confirm(const Backing &first,const Mirror &a,const Backing &second,const Mirror &b) {
    const auto fresh=[&](const Mirror &m) {
        const auto x=reinterpret_cast<uintptr_t>(&m);
        return (x<staging_ ? staging_-x : x-staging_)>=sizeof(m);
    };
    if (phase_!=Phase::prepared || !apart(a,b) || !fresh(a) || !fresh(b) ||
        !inspect(first,a) || !inspect(second,b)) return fail();
    staging_=0;
    phase_=Phase::confirmed;
    return true;
}

bool Space::start(const Backing &b,const firmware::sec2boot::Lease &l) {
    if (phase_!=Phase::confirmed || !same(b) || l.authenticatedAt.generation!=b.generation ||
        l.ticket!=b.ticket || l.bank.shadowStart!=layout_.banks.shadowStart ||
        l.bank.allocationBytes!=layout_.banks.allocationBytes ||
        l.bank.memoryLimit!=layout_.banks.memoryLimit || !transport_.begin(l)) return fail();
    phase_=Phase::started;
    return true;
}

bool Space::step(const Backing &b) {
    if (phase_!=Phase::started || !same(b) || !transport_.step()) return fail();
    return true;
}

bool Space::complete() const {
    return phase_==Phase::started &&
           transport_.state()==firmware::sec2boot::QueueTransport::State::complete;
}

gr::fecs::Session *Space::handoff(const Backing &b,uint32_t cleared) {
    if (!complete() || !same(b) || !session_.start(transport_,cleared)) {
        fail();
        return nullptr;
    }
    phase_=Phase::handed;
    return &session_;
}

bool Space::place(const Backing &b,const gr::Routing &routing,const channel::Mappings &maps,
                  Grant &g,Placement &out) {
    gr::fecs::Sizes sizes{};
    if (phase_!=Phase::handed || !same(b) || session_.state()!=gr::fecs::Session::State::sized ||
        !session_.sizes(sizes) || !separate(b,maps) ||
        !apart(g,out) || !apart(*this,g) || !apart(*this,out) ||
        !apart(b,g) || !apart(b,out) || !apart(maps,g) || !apart(maps,out) ||
        !apart(routing,g) || !apart(routing,out) || !arena_.place(grant_,routing,sizes,out))
        return fail();
    arena_.maps_=maps;
    arena_.pinned_=true;
    g=grant_;
    phase_=Phase::placed;
    return true;
}
}
