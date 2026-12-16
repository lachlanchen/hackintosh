// SPDX-License-Identifier: MIT
// Host-only comparison against an independently supplied nvgpu register map.
#include "../gpu/gp106/CopyStatus.hpp"
#include "../gpu/gp106/CopyFlush.hpp"
#include "../gpu/gp106/FifoRegisters.hpp"
#include <cassert>
#include <cstdio>
using u32=uint32_t;
#include <hw_fifo_gp106.h>
#include <hw_ccsr_gp106.h>
#include <hw_ce_gp106.h>
#include <hw_flush_gp106.h>
#include <hw_mc_gp106.h>

using namespace orchard::pascal::copy::status;
static constexpr u32 bound=0x80000400;

static Result model(u32 word,u32 channel,u32 group,bool dmaWord) {
    if (!word) return Result::idle;
    const auto id=dmaWord ? fifo_pbdma_status_id_v(word) : fifo_engine_status_id_v(word);
    const auto type=dmaWord ? fifo_pbdma_status_id_type_v(word) : fifo_engine_status_id_type_v(word);
    const auto ctx=dmaWord ? fifo_pbdma_status_chan_status_v(word) : fifo_engine_status_ctx_status_v(word);
    const auto valid=dmaWord ? fifo_pbdma_status_chan_status_valid_v() : fifo_engine_status_ctx_status_valid_v();
    const auto chid=dmaWord ? fifo_pbdma_status_id_type_chid_v() : fifo_engine_status_id_type_chid_v();
    if (ctx!=valid || (type==chid ? id!=channel : id!=group)) return Result::reject;
    if (dmaWord) return (word>>16) ? Result::reject : Result::busy;
    if (fifo_engine_status_faulted_v(word) || fifo_engine_status_ctxsw_v(word) ||
        fifo_engine_status_next_id_v(word) || fifo_engine_status_next_id_type_v(word) ||
        (word&(1u<<29))) return Result::reject;
    return fifo_engine_status_engine_v(word)==fifo_engine_status_engine_idle_v() ?
        Result::idle : Result::busy;
}

static void master() {
    assert(mcStall==mc_intr_r(0) && mcNonstall==mc_intr_r(1) && mcLtc==mc_intr_ltc_r());
    assert(mcEnable==mc_enable_r() && mcPb==mc_enable_pb_r());
    const u32 need[]={mc_enable_xbar_enabled_f(),mc_enable_l2_enabled_f(),
        mc_enable_priv_ring_enabled_f(),mc_enable_pfifo_enabled_f(),
        mc_enable_pfb_enabled_f(),mc_enable_hub_enabled_f()};
    unsigned checked=0;
    for (unsigned set=0;set<64;++set) {
        u32 enabled=0;
        for (unsigned i=0;i<6;++i) if (set&(1u<<i)) enabled|=need[i];
        for (unsigned mask=0;mask<32;++mask) {
            u32 pb=0;
            for (unsigned i=0;i<5;++i) pb|=mc_enable_pb_sel_f(mask>>i,i);
            for (unsigned i=0;i<=4;++i) {
                bool good=set==63 && mask<16 && i<4 && (mask&(1u<<i));
                const Enables e{enabled,pb};
                assert(e.pathReady(i)==good);
                const Enables active{enabled|mc_enable_ce2_enabled_f(),pb};
                assert(!e.ready(mc_enable_ce2_m(),i));
                assert(active.ready(mc_enable_ce2_m(),i)==good);
                assert(!active.ready(mc_enable_ce0_m(),i) && !active.ready(0,i));
                assert(!active.ready(mc_enable_ce2_m()|need[0],i));
                ++checked;
            }
        }
    }
    assert((!Enables{UINT32_MAX,15}.pathReady(1) && !Enables{pathMask,15}.pathReady(UINT32_MAX)));
    assert((!Enables{pathMask,0x8000000f}.pathReady(1)));
    std::printf("GP106 MC: %u controller and PBDMA selections compared. No I/O.\n",checked);
}

int main() {
    master();
    namespace flush=orchard::pascal::copy::flush;
    namespace fifo=orchard::pascal::channel::fifo;
    assert(fifo::channels==ccsr_channel_inst__size_1_v() && fifo::channels==ccsr_channel__size_1_v());
    for (u32 i=0;i<fifo::channels;++i) {
        assert(fifo::slot(i)==ccsr_channel_inst_r(i) && fifo::slot(i)+4==ccsr_channel_r(i));
        assert(fifo::slotPage(i)==(ccsr_channel_inst_r(i)&~4095u));
    }
    assert(fifo::slot(fifo::channels)==UINT32_MAX && fifo::slotPage(fifo::channels)==UINT32_MAX);
    assert(fifo::slot(UINT32_MAX)==UINT32_MAX && fifo::slotPage(UINT32_MAX)==UINT32_MAX);
    std::printf("GP106 channels: %u instance/control pairs checked. No I/O.\n",fifo::channels);
    assert(fifo::lists==fifo_eng_runlist__size_1_v() && fifo::lists==fifo_eng_runlist_base__size_1_v());
    assert(fifo::pending==fifo_eng_runlist_pending_true_f() && fifo::preempt==fifo_preempt_r());
    for (u32 i=0;i<fifo::lists;++i) assert(fifo::status(i)==fifo_eng_runlist_r(i));
    for (u32 i=fifo::lists;i<16;++i) assert(fifo::status(i)==UINT32_MAX);
    assert(fifo::status(UINT32_MAX)==UINT32_MAX);
    assert(flush::base+flush::framebuffer==flush_fb_flush_r());
    assert(flush::base+flush::dirty==flush_l2_flush_dirty_r());
    assert(flush::request==flush_fb_flush_pending_busy_f());
    assert(flush::request==flush_l2_flush_dirty_pending_busy_f());
    assert(engines==fifo_engine_status__size_1_v() && queues==fifo_pbdma_status__size_1_v());
    for (unsigned i=0;i<engines;++i) assert(engine(i)==fifo_engine_status_r(i));
    for (unsigned i=0;i<queues;++i) assert(dma(i)==fifo_pbdma_status_r(i));
    for (unsigned i=0;i<4;++i) assert(interrupt(i)==ce_intr_status_r(i));
    assert(fifoInterrupt==fifo_intr_0_r() && mmuFault==fifo_intr_mmu_fault_id_r() &&
           dmaInterrupt==fifo_intr_pbdma_id_r());
    unsigned count=0,flushes=0;
    for (u32 lo=0;lo<65536;++lo) {
        const u32 id=lo%4096;
        for (u32 hi=0;hi<=16;++hi) {
            const u32 word=lo|(hi ? 1u<<(hi+15) : 0);
            const bool fb=flush_fb_flush_pending_v(word) || flush_fb_flush_outstanding_v(word);
            const bool l2=flush_l2_flush_dirty_pending_v(word) || flush_l2_flush_dirty_outstanding_v(word);
            assert(fb==l2);
            const auto expected=word>>2 ? flush::State::invalid :
                fb ? flush::State::busy : flush::State::empty;
            assert(flush::state(word)==expected);
            ++flushes;
            for (u32 flip=0;flip<=1;++flip) {
                const auto owner=id^flip;
                const Sample eng{0,0,0,0,word,0,bound},queue{0,0,0,0,0,word,bound};
                assert(inspect(eng,owner,owner,bound)==model(word,owner,owner,false));
                assert(inspect(queue,owner,owner,bound)==model(word,owner,owner,true));
                count+=2;
            }
        }
    }
    std::printf("GP106 status: %u register classifications match the host reference. No I/O.\n",count);
    std::printf("GP106 flush: %u words checked against FB and dirty L2 fields. No I/O.\n",flushes);
}
