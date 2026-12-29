// SPDX-License-Identifier: MIT
// Host-side conformance against the pinned GP106 register definitions.
#include "../gpu/gp106/UploadBarrier.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <vector>

using u32=uint32_t;
#include <hw_fb_gp106.h>
#include <hw_flush_gp106.h>

using namespace orchard::pascal::frame::acr;
namespace b=barrier;
using Op=UploadSync;
constexpr uint64_t root=0x85c2ef3000ULL;
constexpr u32 idle=0x18000;

static void fields() {
    assert(b::fb==flush_fb_flush_r() && b::dirty==flush_l2_flush_dirty_r() &&
           b::evict==flush_l2_system_invalidate_r());
    assert(b::flush::request==flush_fb_flush_pending_busy_f() &&
           b::flush::request==flush_l2_flush_dirty_pending_busy_f() &&
           b::flush::request==flush_l2_system_invalidate_pending_busy_f());
    for (u32 i=0;i<=3;++i) {
        const auto busy=b::flush::state(i)==b::flush::State::busy;
        assert(busy==bool(flush_fb_flush_pending_v(i)|flush_fb_flush_outstanding_v(i)));
        assert(busy==bool(flush_l2_flush_dirty_pending_v(i)|flush_l2_flush_dirty_outstanding_v(i)));
        assert(busy==bool(flush_l2_system_invalidate_pending_v(i)|flush_l2_system_invalidate_outstanding_v(i)));
    }
    assert(b::control==fb_mmu_ctrl_r() && b::pdb==fb_mmu_invalidate_pdb_r() &&
           b::command==fb_mmu_invalidate_r());
    for (u32 n=0;n<512;++n) {
        const u32 word=(n<<15)|0xa5007fff;
        assert(b::space(word)==bool(fb_mmu_ctrl_pri_fifo_space_v(word)));
        assert(b::empty(word)==bool(fb_mmu_ctrl_pri_fifo_empty_v(word)));
    }
    assert(b::allVA==(fb_mmu_invalidate_trigger_true_f()|fb_mmu_invalidate_all_va_true_f()));
    assert(!(b::allVA&fb_mmu_invalidate_all_pdb_true_f()));
    for (unsigned i=12;i<40;++i) {
        for (uint64_t addr:{uint64_t(1)<<i, (uint64_t(2)<<i)-4096}) {
            assert(b::fits(addr));
            assert(b::directory(addr)==(fb_mmu_invalidate_pdb_addr_f(addr>>12)|
                                         fb_mmu_invalidate_pdb_aperture_sys_mem_f()));
        }
    }
}

struct Event {
    char kind;
    u32 reg,word;
};

struct Bus {
    std::vector<Event> events;
    unsigned i=0,stop=UINT32_MAX;
    bool failed=false;
    bool step(char kind,u32 reg,u32 &v) {
        assert(i<events.size() && !failed);
        const auto &e=events[i++];
        assert(e.kind==kind && e.reg==reg);
        if (kind=='r') v=e.word;
        else assert(e.word==v);
        failed=i==stop;
        return !failed;
    }
    bool read(u32 r,u32 &v) { return step('r',r,v); }
    bool write(u32 r,u32 v) { return step('w',r,v); }
    bool pause(u32 us) { return step('p',0,us); }
    void timeout(u32 r,u32 word,unsigned limit,unsigned us) {
        for (unsigned j=0;j<limit;++j) {
            if (j) events.push_back({'p',0,us});
            events.push_back({'r',r,word});
        }
    }
    void flush(u32 r) {
        events.insert(events.end(),{{'r',r,0},{'w',r,1},{'r',r,3},{'p',0,5},
                                     {'r',r,2},{'p',0,5},{'r',r,1},{'p',0,5},{'r',r,0}});
    }
    void run(Op op,bool pass) {
        assert(b::complete(*this,op,root)==pass && i==events.size() && !failed);
        if (!pass) return;
        for (stop=1;stop<=events.size();++stop) {
            failed=false;
            i=0;
            assert(!b::complete(*this,op,root) && failed && i==stop);
        }
    }
};

extern "C" unsigned reference(uint64_t,unsigned,u32 *,unsigned);

// Consume the actual upstream trace, adding only the three initial idle
// reads we require to avoid taking over outstanding cache operations.
static unsigned compare() {
    unsigned checked=0;
    for (unsigned bit=12;bit<40;++bit) for (auto delay:{0u,1u,2u,3u,7u,19u,99u}) {
        const uint64_t addr=uint64_t(1)<<bit;
        u32 words[3200];
        const auto count=reference(addr,delay,words,3200);
        Bus bus;
        for (unsigned i=0;i<count;i+=3) {
            const char op=char(words[i]);
            const auto reg=words[i+1];
            if (op=='w' && (reg==b::fb || reg==b::dirty || reg==b::evict))
                bus.events.push_back({'r',reg,0});
            bus.events.push_back({op,reg,words[i+2]});
        }
        assert(b::complete(bus,Op::visibility,addr));
        assert(b::complete(bus,Op::invalidate,addr));
        assert(bus.i==bus.events.size());
        ++checked;
    }
    return checked;
}

int main() {
    fields();
    std::printf("Compared %u ordered nvgpu bus traces. ",compare());
    Bus no;
    for (auto op:{Op::drain,Op::visibility,Op::invalidate}) {
        assert(!b::complete(no,op,0));
        for (unsigned n=0;n<64;++n) {
            if (n>=12 && n<40) continue;
            uint64_t invalid=root|(uint64_t(1)<<n);
            assert(!b::fits(invalid) && !b::directory(invalid) && !b::complete(no,op,invalid));
        }
    }
    for (u32 reg:{b::fb,b::dirty,b::evict}) {
        const auto op=reg==b::fb ? Op::drain : Op::visibility;
        Bus prefix;
        if (reg!=b::fb) prefix.flush(b::fb);
        if (reg==b::evict) prefix.flush(b::dirty);
        if (reg!=b::dirty) {
            auto success=prefix;
            success.flush(reg);
            success.run(op,true);
        }
        for (u32 bad:{1u,2u,3u,4u,UINT32_MAX}) {
            auto stale=prefix;
            stale.events.push_back({'r',reg,bad});
            stale.run(op,false);
        }
        prefix.events.insert(prefix.events.end(),{{'r',reg,0},{'w',reg,1}});
        for (u32 bad:{4u,0x80000000u,UINT32_MAX}) {
            auto invalid=prefix;
            invalid.events.push_back({'r',reg,bad});
            invalid.run(op,false);
        }
        prefix.timeout(reg,1,reg==b::fb ? 100 : reg==b::dirty ? 2000 : 200,5);
        prefix.run(op,false);
    }
    Bus before;
    for (unsigned after=0;after<=1;++after) {
        for (u32 word:{0u,0x8000u,0x10000u,UINT32_MAX}) {
            auto busy=before;
            busy.timeout(b::control,word,word==UINT32_MAX ? 1 : 1000,2);
            busy.run(Op::invalidate,false);
        }
        before.events.insert(before.events.end(),{{'r',b::control,0x8000},{'p',0,2},
                                                   {'r',b::control,0x10000},{'p',0,2},
                                                   {'r',b::control,idle}});
        if (!after) {
            before.events.push_back({'w',b::pdb,0x85c2ef32});
            before.events.push_back({'w',b::command,0x80000001});
        }
    }
    before.run(Op::invalidate,true);
    std::puts("GP106: 512 FIFO states, 56 directories, 48 interrupted operations, 3 flush and 2 MMU deadlines.");
}
