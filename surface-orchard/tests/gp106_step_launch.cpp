#include "../gpu/gp106/StepLaunch.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <fstream>

namespace p = orchard::pascal;
static uint32_t read32(const uint8_t *v) {
    return v[0] | uint32_t(v[1])<<8 | uint32_t(v[2])<<16 | uint32_t(v[3])<<24;
}
int main(int argc, char **argv) {
    std::array<uint8_t,p::bytes+1> image;
    image.fill(0xbd);
    const p::Arena owned{0x2300000000,0x2300004000,p::bytes};
    constexpr uint32_t tag=0x13570000;
    auto test = [&](p::Arena a,size_t size) { return p::initialize(a,tag,image.data(),size); };
    assert(!test(owned,p::bytes-1));
    assert(!p::initialize(owned,0,image.data(),image.size()));
    assert(!p::initialize(owned,UINT32_MAX-23,image.data(),image.size()));
    assert(!p::initialize(owned,tag,nullptr,image.size()));
    for (auto a : {p::Arena{0,0,p::bytes}, {1,4096,p::bytes}, {0,1,p::bytes},
                   {0,4096,p::bytes-1}, {owned.programRegion,owned.gpuBase,UINT64_MAX},
                   {owned.programRegion+0x100000000ull,owned.gpuBase,p::bytes},
                   {0,0x100000000ull,p::bytes}, {0,p::vaLimit-4096,p::bytes}}) {
        assert(!test(a,image.size()));
    }
    assert(std::all_of(image.begin(),image.end(),[](uint8_t b){ return b == 0xbd; }));
    p::FifoEntry entry{0x89,0xab};
    assert(!p::fifoEntry(owned,24,entry) && !p::fifoEntry({0,0,0},0,entry));
    assert(entry.lo==0x89 && entry.hi==0xab);
    // Last legal VA and token. Neither QMD nor push pointer loses address bit 39.
    const p::Arena edge{0xff00000000,p::vaLimit-32768,32768};
    assert(p::initialize(edge,UINT32_MAX-24,image.data(),image.size()));
    assert(read32(&image[p::qmd+23*256+25*4])==UINT32_MAX);
    assert(read32(&image[p::commands+23*64+6*4])==0xffffffb7);
    assert(p::fifoEntry(edge,23,entry) && entry.lo==0xffffe5c0 && entry.hi==0x24ff);
    // CB0 and completion VA can cross 4 GiB while the code stays in its original region.
    const p::Arena crossing{0x2300000000,0x23fffff000,32768};
    assert(test(crossing,p::bytes));
    assert(read32(&image[p::qmd+33*4])==0x00a80024);
    assert(read32(&image[p::qmd+24*4])==0x80000024);
    assert(test(owned,p::bytes) && image.back() == 0xbd);
    // Independent little-endian wire fixture, not decoded with the packing macros.
    std::array<uint32_t,64> golden{};
    golden[4]=0x440; golden[8]=0x4000; golden[11]=0x04014000;
    golden[12]=golden[13]=golden[14]=1; golden[18]=0x00200021; golden[19]=0x00010001;
    golden[20]=1; golden[30]=0x07000000; golden[32]=0x5000; golden[33]=0x00a80023;
    for (unsigned i=0;i<24;++i) {
        golden[23]=0xb000+64*i; golden[24]=0x80000023; golden[25]=tag+i+1;
        for (unsigned j=0;j<64;++j) assert(read32(&image[8192+256*i+4*j])==golden[j]);
        const uint32_t packet[9]={0x20022582,0x23,0,0x200120a6,0,0x200120ad,0x23000060+i,0x200120af,3};
        for (unsigned j=0;j<9;++j) assert(read32(&image[24576+64*i+4*j])==packet[j]);
        for (unsigned j=36;j<64;++j) assert(!image[24576+64*i+j]);
        assert(p::fifoEntry(owned,i,entry) && entry.lo==0xa000+64*i && entry.hi==0x2423);
    }
    assert(std::all_of(image.begin()+28672,image.begin()+32768,[](uint8_t b){return !b;}));
    assert(!std::memcmp(image.data()+p::code,orchard::step::code,sizeof(orchard::step::code)));
    const auto cb = image.data()+p::constants;
    assert(std::all_of(cb,cb+0x140,[](uint8_t b){return !b;}));
    assert(read32(cb+0x140)==0x8000 && read32(cb+0x144)==0x23);
    assert(read32(cb+0x148)==0x9000 && read32(cb+0x14c)==0x23);
    for (int lane=0;lane<32;++lane) {
        assert(read32(image.data()+p::weights+4*lane)==0);
        uint32_t raw=read32(image.data()+p::labels+4*lane);
        float label;
        std::memcpy(&label,&raw,sizeof(label));
        assert(label==float(lane-15)/8);
    }
    if (argc==2) {
        std::ofstream file(argv[1],std::ios::binary);
        file.write(reinterpret_cast<const char *>(image.data()),p::bytes);
        file.close();
        assert(file.good());
    }
}
