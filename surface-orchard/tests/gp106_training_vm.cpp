#include "../gpu/gp106/TrainingVM.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>

namespace v=orchard::pascal::vm;
static uint64_t word(const uint8_t *p) {
    uint64_t x=0;
    for (unsigned i=0;i<8;++i) x|=uint64_t(p[i])<<(8*i);
    return x;
}
int main() {
    // Deliberately discontinuous, high IOVAs for the scatter/gather allocation.
    v::DmaPages bus{};
    for (unsigned i=0;i<13;++i) bus[i]=(1ull<<47)-4096ull*(1+(i*5)%13);
    std::array<uint8_t,53249> image;
    image.fill(0xbd);
    auto build=[&]{return v::build(bus,0x88776600,image.data(),53248);};
    assert(!v::build(bus,1,nullptr,53248) && !v::build(bus,1,image.data(),53247));
    assert(!v::build(bus,UINT32_MAX,image.data(),image.size()));
    for (unsigned i=0;i<13;++i) {
        const uint64_t save=bus[i];
        for (uint64_t bad : std::array<uint64_t,4>{0,bus[(i+1)%13],save+1,1ull<<47}) {
            bus[i]=bad;
            assert(!build());
        }
        bus[i]=save;
    }
    assert(std::all_of(image.begin(),image.end(),[](uint8_t x){return x==0xbd;}));
    assert(build() && image.back()==0xbd);
    const auto expected=image;
    auto matches=[&]{return v::initialImage(image.data(),v::extent,expected.data());};
    assert(matches());
    assert(!v::initialImage(nullptr,v::extent,expected.data()));
    assert(!v::initialImage(image.data(),v::extent,nullptr));
    assert(!v::initialImage(image.data(),v::extent,image.data()));
    assert(!v::initialImage(image.data(),v::extent-1,expected.data()));
    auto corrupt=[&](size_t offset) {
        image[offset]^=0x80;
        assert(!matches());
        image[offset]^=0x80;
    };
    corrupt(191); corrupt(5*4096+127); corrupt(4*4096+127);
    corrupt(4096+320);
    for (unsigned i=0;i<24;++i) {
        corrupt(2*4096+i*256+12);
        corrupt(6*4096+i*64+31);
        corrupt(7*4096+i*64+3);
    }
    for (unsigned i=8;i<13;++i) {
        corrupt(i*4096);
        corrupt((i+1)*4096-1);
    }
    corrupt(12*4096+3*8);
    assert(matches());
    // Independent five-level walk of VA 0x633dc03000 plus each page offset.
    // Verify every unused slot, both halves of PDE0, permissions and scatter order.
    unsigned nonzero=0;
    for (unsigned table=8;table<13;++table) for (unsigned slot=0;slot<512;++slot) {
        const uint64_t entry=word(&image[4096*table+8*slot]);
        const unsigned branch[]={0,1,281,477}; // 2*238+1 selects the small-page half
        uint64_t expected=0;
        if (table<12 && slot==branch[table-8]) expected=(bus[table+1]>>4)|0x0c;
        if (table==12 && slot>=3 && slot<11) {
            unsigned i=slot-3;
            const unsigned flags[]={0x4d,0x4d,0x0d,0x0d,0x0d,0x4d,0x4d,0x0d};
            expected=(bus[i]>>4)|flags[i];
        }
        assert(entry==expected);
        nonzero+=(entry!=0);
    }
    assert(nonzero==12);
    assert(word(&image[4096+320])==0x633dc07000ull);
    assert(word(&image[4096+328])==0x633dc08000ull);
    assert(!std::memcmp(image.data(),orchard::step::code,sizeof(orchard::step::code)));
}
