// SPDX-License-Identifier: MIT
#include "CopyTrial.hpp"

namespace orchard::pascal::copy {
namespace {
bool valid(const Plan &plan) {
    if (!plan.tag || plan.tag==UINT32_MAX) return false;
    const auto &s=plan.slots;
    const auto &h=plan.system;
    if (h.any()) {
        if (!h.valid() || s.channel || s.group || s.runQueue || s.instanceVram || s.userdPoolVram ||
            s.vramBytes || !s.capacity || s.capacity>4096 || (s.capacity&(s.capacity-1))) return false;
    } else if (!channel::validSlots(s)) return false;
    const auto limit=1ull<<(h.any()?systemDataBits:vm::dmaBits);
    for (unsigned i=0;i<pages;++i) {
        if (!plan.io[i] || plan.io[i]>=limit || (plan.io[i]&(page-1))) return false;
        if (plan.io[i]==h.instance || plan.io[i]==h.userd || plan.io[i]==h.list) return false;
        for (unsigned j=0;j<i;++j) if (plan.io[i]==plan.io[j]) return false;
    }
    return true;
}

void tables(Data &data,const Plan &plan) {
    // One 4 KiB leaf table. Leave a faulting page on either side of
    // every data page, and no CPU-owned page table in the leaf set.
    constexpr auto first=address(source);
    auto link=[&](Piece parent,unsigned index,Piece child,uint64_t flags) {
        put64(data.block[parent]+8*index,(plan.io[child]>>4)|flags);
    };
    link(root,first>>47,level2,0x0c);
    link(level2,(first>>38)&511,level1,0x0c);
    link(level1,(first>>29)&511,level0,0x0c);
    link(level0,2*((first>>21)&255)+1,small,0x0c);
    for (unsigned i=source;i<=ring;++i) {
        const Piece piece=static_cast<Piece>(i);
        link(small,(address(piece)>>12)&511,piece,
             piece==destination || piece==fence ? 0x0d : 0x4d);
    }
}

constexpr uint32_t packet(unsigned offset,unsigned count) {
    // C06F incrementing, subchannel four, word offsets.
    return (1u<<29)|(count<<16)|(4u<<13)|(offset>>2);
}

void commands(uint8_t *fifo,uint32_t tag,bool coherent) {
    constexpr auto bind=address(ring)+channel::bindOffset;
    constexpr auto push=bind+channel::bindWords*4;
    constexpr auto input=address(source)+readOffset;
    constexpr auto output=address(destination)+writeOffset;
    constexpr auto release=address(fence)+releaseOffset;
    put64(fifo,bind|(uint64_t{channel::bindWords}<<42));
    put64(fifo+8,push|(uint64_t{transferWords}<<42));
    // The GP106 nvgpu HAL uses class A. Keep class B for the separately
    // verified VRAM image. Only a common subset of methods is used.
    // Flush and release one word. No interrupts, reduction or remap.
    constexpr uint32_t launch=2u|(1u<<2)|(1u<<3)|(1u<<7)|(1u<<8)|(1u<<9);
    const uint32_t code[]={
        packet(0,1),coherent?0xc0b5u:0xc1b5u,
        packet(0x240,3),uint32_t(release>>32),uint32_t(release),tag,
        packet(0x400,8),uint32_t(input>>32),uint32_t(input),uint32_t(output>>32),uint32_t(output),
        readPitch,writePitch,width,rows,
        packet(0x300,1),launch
    };
    static_assert(sizeof(code)==(channel::bindWords+transferWords)*4);
    for (unsigned i=0;i<sizeof(code)/4;++i) put32(fifo+channel::bindOffset+4*i,code[i]);
}
}

bool Trial::prepare(const Plan &plan) {
    if (tag || !valid(plan)) return false;
    auto &host=image.host;
    channel::encodeChannelControl(plan.slots,plan.io[root],address(ring),image,plan.system.userd);
    tables(host,plan);
    commands(host.block[ring],plan.tag,plan.system.any());
    for (unsigned i=0;i<page;++i) {
        const uint8_t seed=uint8_t(plan.tag>>(8*(i%4)));
        host.block[source][i]=uint8_t((i*37u)^(i>>5)^seed);
        host.block[destination][i]=uint8_t(0x91u^(i*17u));
        host.block[fence][i]=uint8_t(0x73u^(i*11u));
    }
    // Every copied byte must change. A short copy cannot pass by chance.
    for (unsigned line=0;line<rows;++line)
        for (unsigned i=0;i<width;++i)
            host.block[destination][writeOffset+line*writePitch+i]=
                uint8_t(~host.block[source][readOffset+line*readPitch+i]);
    put32(host.block[fence]+releaseOffset,~plan.tag);
    tag=plan.tag;
    return true;
}

State Trial::check(const Data &observed) const {
    const auto a=reinterpret_cast<uintptr_t>(this),b=reinterpret_cast<uintptr_t>(&observed);
    if (!tag || (a<=b ? b-a<sizeof(*this) : a-b<sizeof(observed))) return State::invalid;
    const auto &original=image.host.block;
    for (unsigned i=0;i<pages;++i)
        if (i!=destination && i!=fence && __builtin_memcmp(original[i],observed.block[i],page))
            return State::invalid;
    if (!__builtin_memcmp(original[destination],observed.block[destination],page) &&
        !__builtin_memcmp(original[fence],observed.block[fence],page)) return State::initial;
    for (unsigned i=0;i<page;++i) {
        uint8_t expected=original[fence][i];
        if (i>=releaseOffset && i<releaseOffset+4)
            expected=uint8_t(tag>>(8*(i-releaseOffset)));
        if (observed.block[fence][i]!=expected) return State::invalid;
        expected=original[destination][i];
        if (i>=writeOffset) {
            const unsigned line=(i-writeOffset)/writePitch,x=(i-writeOffset)%writePitch;
            if (line<rows && x<width) expected=original[source][readOffset+line*readPitch+x];
        }
        if (observed.block[destination][i]!=expected) return State::invalid;
    }
    return State::completed;
}
}
