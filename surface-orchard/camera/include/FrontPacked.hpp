#pragma once
#include "OrchardFrontVideo.h"

namespace orchard::packed {
static_assert(__BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__, "Packed IPU3 conversion needs little-endian loads");
// IPU3 stores 25 RAW10 sites in 32 bytes. Track the six padding bits if
// a quartet of input sites or a pair of output sites crosses a block.
struct Position { uint16_t offset; uint8_t shift, split; };
template<unsigned Step,unsigned Count>
struct Columns {
    Position at[Count]{};
    constexpr Columns() {
        for (unsigned i=0;i<Count;++i) {
            unsigned x=i*Step, k=x%25;
            at[i]={uint16_t(32*(x/25)+10*k/8),uint8_t(10*k%8),uint8_t(k+Step>25 ? 10*(25-k) : 0)};
        }
    }
};
static constexpr Columns<4,640> columns;
static constexpr Columns<2,320> pairs;
static_assert(columns.at[319].offset+8<=1664 && columns.at[639].offset+8<=3328,
              "Every 64-bit read, including the last, must stay in one row");
static_assert(pairs.at[319].offset+4<=832, "Output write must stay in one row");

inline uint64_t unpack(const uint8_t *row,Position pos) {
    uint64_t word;
    __builtin_memcpy(&word,row+pos.offset,sizeof(word));
    word>>=pos.shift;
    if (pos.split) {
        const uint64_t keep=(uint64_t(1)<<pos.split)-1;
        word=(word & keep) | ((word>>6) & ~keep);
    }
    return word;
}

inline void put(uint8_t *row,Position pos,uint32_t even,uint32_t odd) {
    uint8_t *dst=row+pos.offset;
    uint32_t word=(even | (odd<<(pos.split ? 16 : 10)))<<pos.shift;
    word|=*dst;
    __builtin_memcpy(dst,&word,sizeof(word));
}

template<unsigned N, unsigned Parts>
bool reduce(const uint8_t *const (&src)[Parts],size_t length,unsigned stride,
            OCFrontPacket &out,uint64_t seq,uint64_t us) {
    static_assert((N==2 && Parts==1) || (N==4 && Parts==4), "fixed sensor inputs");
    constexpr unsigned rows=480/Parts, samples=N*N;
    if (stride!=832*N || length!=480*N*stride || !seq || !us || us>INT64_MAX/1000) return false;
    for (auto part:src) if (!part) return false;
    __builtin_memset(out.raw,0,OCFrontBytes);
    for (unsigned y=0;y<480;++y) {
        auto dst=out.raw+832*y;
        const auto first=src[y/rows]+stride*(N*(y%rows)-(N-1)*(y&1));
        for (unsigned x=0;x<320;++x) {
            // Two 10-bit values per accumulator, spaced 20 bits apart.
            // The largest partial sum is 8 * 1023, so they cannot overlap.
            uint64_t even=0,odd=0;
            for (unsigned j=0;j<N/2;++j) {
                const Position pos=columns.at[N*x/2+j];
                for (unsigned i=0;i<N;++i) {
                    const auto word=unpack(first+2*i*stride,pos);
                    even+=word&0x3ff003ff;
                    odd+=(word>>10)&0x3ff003ff;
                }
            }
            put(dst,pairs.at[x],uint32_t(((even&65535)+(even>>20)+samples/2)/samples),
                                 uint32_t(((odd&65535)+(odd>>20)+samples/2)/samples));
        }
    }
    out.header={OC_FRONT_MAGIC,OC_FRONT_VERSION,sizeof(out.header),OCFrontWidth,OCFrontHeight,
                OCFrontStride,OCFrontBytes,1,seq,us*1000};
    return true;
}
}
