// SPDX-License-Identifier: MIT
#include "gp106_copy_model.hpp"
#include "../gpu/gp106/FifoRegisters.hpp"
#include <cstdio>
#include <memory>

using namespace orchard::pascal;
using namespace orchard::pascal::copy;
extern "C" bool system_reference(const uint64_t *,const uint64_t *,const uint8_t *,
                                 const uint8_t *,const uint8_t *,const uint32_t *);
extern "C" bool channel_reference(uint32_t,uint32_t,uint32_t,uint32_t);

int main(int argc,char **argv) {
    assert(argc==2);
    namespace fifo=channel::fifo;
    for (uint32_t value=0;value<65536;++value) {
        const bool enabled=channel_reference(value,fifo::enable,fifo::disable,fifo::reload);
        assert(fifo::channelState(value,enabled)==!(value&0xd00));
        assert(!fifo::channelState(value,!enabled));
    }
    constexpr auto target=channel::Target::coherent;
    uint64_t random=0xd39e258a197b75c7ull;
    auto sample=[&](unsigned bits) {
        random^=random<<13;
        random^=random>>7;
        random^=random<<17;
        return (random&((1ull<<bits)-1))&~uint64_t(page-1);
    };
    for (unsigned n=0;n<1024;++n) {
        Plan p{{0,0,0,4096,0,0,0},{},n+1};
        uint64_t controls[3]={page,0x100000000ull,(1ull<<40)-page};
        if (n<3) {
            for (unsigned i=0;i<pages;++i) p.io[i]=(1ull<<40)-(i+2)*page;
        } else {
            for (auto &a:controls) a=sample(40);
            for (auto &a:p.io) a=sample(40);
            if (n==3) p.io[root]=(1ull<<40)-page;
        }
        p.system={controls[n%3],controls[(n+1)%3],controls[(n+2)%3]};
        auto trial=std::make_unique<Trial>();
        assert(trial->prepare(p));
        const auto &image=*trial->reference();
        const uint64_t physical[]={p.system.instance,p.system.userd,p.system.list};
        uint32_t trace[]={0x80000000u|channel::pageWord(target,p.system.instance),
                          0x400,channel::pageWord(target,p.system.list),0x300002,0x300000};
        const auto check=[&](const Image &candidate) {
            return system_reference(p.io,physical,candidate.instance,candidate.runlist,
                                    candidate.host.block[root],trace);
        };
        assert(check(image));
        if (n<3) {
            auto changed=std::make_unique<Image>(image);
            for (auto &word:trace) { word^=1; assert(!check(image)); word^=1; }
            changed->instance[13]^=1;
            assert(!check(*changed));
            changed->instance[13]^=1;
            changed->runlist[12]^=1;
            assert(!check(*changed));
            changed->runlist[12]^=1;
            for (unsigned i=root;i<=small;++i) {
                changed->host.block[i][page-1]^=1;
                assert(!check(*changed));
                changed->host.block[i][page-1]^=1;
            }
            assert(check(*changed));
        }
    }
    std::printf("%s: matched 1024 coherent instance pages, runlists, register fields and five-table GMMUs. "
                "36 mismatches rejected. Host only.\n",argv[1]);
}
