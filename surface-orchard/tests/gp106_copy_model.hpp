// SPDX-License-Identifier: MIT
#pragma once
#ifdef KERNEL
#error "Test only"
#endif
#include "../gpu/gp106/CopyTrial.hpp"
#include <cassert>
#include <cstring>

namespace orchard::pascal::copy::model {
inline uint64_t read(const uint8_t *p, unsigned count=8) {
    uint64_t n=0;
    for (unsigned i=0;i<count;++i) n |= uint64_t(p[i])<<(i*8);
    return n;
}

inline void transfer(uint32_t tag,Data &d,bool coherent=false) {
    // Model only the one checked-in operation. Validate the entire
    // command stream before indexing local arrays with decoded fields.
    const uint8_t *fifo=d.block[ring];
    auto word=[&](unsigned i) { return uint32_t(read(fifo+2048+4*i,4)); };
    assert(read(fifo)==(0x6123407800ull|(2ull<<42)));
    assert(read(fifo+8)==(0x6123407808ull|(15ull<<42)));
    for (unsigned i=16;i<2048;++i) assert(!fifo[i]);
    for (unsigned i=2116;i<4096;++i) assert(!fifo[i]);
    assert(word(0)==0x20018000 && word(1)==(coherent?0xc0b5:0xc1b5) && word(2)==0x20038090);
    assert(word(3)==0x61 && word(4)==0x23405080 && word(5)==tag);
    assert(word(6)==0x20088100 && word(7)==0x61 && word(8)==0x23401080);
    assert(word(9)==0x61 && word(10)==0x23403100);
    assert(word(11)==1088 && word(12)==1152 && word(13)==1024 && word(14)==3);
    assert(word(15)==0x200180c0 && word(16)==0x38e);
    for (unsigned y=0;y<word(14);++y) {
        auto from=d.block[source]+(word(8)&4095)+y*word(11);
        auto to=d.block[destination]+(word(10)&4095)+y*word(12);
        for (unsigned i=0;i<word(13);++i) assert(from[i]!=to[i]);
        std::memcpy(to,from,word(13));
    }
    assert(read(d.block[fence]+128,4)==~tag);
}
}
