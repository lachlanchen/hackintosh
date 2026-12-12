#include "FrontField.hpp"
#include "FrontPacked.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <ctime>

using namespace orchard;
static uint8_t image[4][480*3328];
static OCFrontPacket original,packedData;
static const uint8_t *parts[4]={image[0],image[1],image[2],image[3]};
static const uint8_t *small[1]={image[0]};

template<unsigned N>
static void compare(unsigned seq) {
    constexpr size_t size=sizeof(image)/(N==4?1:4);
    if constexpr (N==4) {
        assert(reduceFull(parts,size,3328,original,seq,seq));
        assert(packed::reduce<N>(parts,size,3328,packedData,seq,seq));
    } else {
        assert(downsample(small[0],size,1664,original,seq,seq));
        assert(packed::reduce<N>(small,size,1664,packedData,seq,seq));
    }
    assert(!memcmp(&original,&packedData,sizeof(original)));
}

static unsigned measure(bool fast,unsigned n) {
    const auto start=clock();
    constexpr unsigned loops=8;
    for (unsigned i=1;i<=loops;++i) {
        bool ok;
        if (n==4)
            ok=fast ? packed::reduce<4>(parts,sizeof(image),3328,packedData,i,i)
                    : reduceFull(parts,sizeof(image),3328,original,i,i);
        else
            ok=fast ? packed::reduce<2>(small,sizeof(image[0]),1664,packedData,i,i)
                    : downsample(small[0],sizeof(image[0]),1664,original,i,i);
        assert(ok);
        __asm__ volatile("" : : : "memory");
    }
    return unsigned((clock()-start)*1000000ull/(loops*CLOCKS_PER_SEC));
}

int main() {
    assert(!packed::reduce<4>(parts,sizeof(image)-1,3328,packedData,1,1));
    assert(!packed::reduce<2>(small,sizeof(image[0]),1663,packedData,1,1));
    assert(!packed::reduce<4>(parts,sizeof(image),3328,packedData,0,1));
    assert(!packed::reduce<4>(parts,sizeof(image),3328,packedData,1,0));
    assert(!packed::reduce<4>(parts,sizeof(image),3328,packedData,1,INT64_MAX/1000+1));
    for (unsigned i=0;i<4;++i) {
        parts[i]=nullptr;
        assert(!packed::reduce<4>(parts,sizeof(image),3328,packedData,1,1));
        parts[i]=image[i];
    }
    uint32_t state=0xf579a6e1u;
    for (unsigned k=0;k<10;++k) {
        if (k<2) memset(image,k ? 255 : 0,sizeof(image));
        else for (auto &strip:image) for (auto &byte:strip) {
            state=1664525*state+1013904223;
            byte=k==2 ? uint8_t(state) : uint8_t(state>>24);
        }
        compare<2>(k+1);
        compare<4>(k+1);
    }
    puts("Twenty whole RAW10 packets match, including headers, block padding and all band boundaries.");
    for (unsigned n=2;n<=4;n+=2) {
        unsigned before=measure(false,n),after=measure(true,n);
        assert(!memcmp(&original,&packedData,sizeof(original)));
        printf("%ux%u conversion us/frame, reference %u, packed %u\n",640*n,480*n,before,after);
    }
}
