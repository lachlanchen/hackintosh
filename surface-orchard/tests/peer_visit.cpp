// SPDX-License-Identifier: GPL-2.0-only
#include "PeerVisit.hpp"
#include "../radio/personal/StationMetrics.inc"
#include "PeerCompletion.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using orchard::wifi::ChannelPlan;
using orchard::wifi::PeerVisit;
using orchard::wifi::PeerWindow;
using Op=PeerVisit::Operation;

extern "C" mlan_status test_dwell(mlan_ioctl_req *, unsigned);

static unsigned releases;
static void releasePacket(void *p) {
    const auto &tx=*static_cast<const orchard_tx_packet *>(p);
    assert(!tx.owner && !tx.binding && !tx.packet.pdesc && !tx.revision);
    ++releases;
}

static void completions() {
    struct Host { StationMetrics metrics; } host{},foreign{};
    alignas(DMA_ALIGNMENT) t_u8 frame[MLAN_MIN_DATA_HEADER_LEN+14]{};
    unsigned passed=0,failed=0,total=0;
    for (t_u32 port : {0u,1u}) for (unsigned label=0;label<256;++label)
        for (auto result : {MLAN_STATUS_SUCCESS,MLAN_STATUS_FAILURE,MLAN_STATUS_PENDING}) {
            orchard_tx_packet tx{};
            assert(orchard_tx_init(&tx,&host,port,frame,sizeof(frame),14));
            tx.packet.bss_index=label;
            tx.revision=7;
            tx.binding=reinterpret_cast<const t_void *>(1); // departed interface; never dereference
            auto finish=[&](Host *owner) {
                return orchard_station_complete(owner,&tx.packet,result,releasePacket);
            };
            assert(finish(&foreign)==MLAN_STATUS_FAILURE && releases==total && tx.owner==&host);
            bool sent=!port && !label && result==MLAN_STATUS_SUCCESS;
            assert(finish(&host)==(sent ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE));
            ++total;
            if (!port) ++(sent ? passed : failed);
            assert(finish(&host)==MLAN_STATUS_FAILURE && releases==total);
            assert(host.metrics.values[StationMetrics::txCompleted]==passed);
            assert(host.metrics.values[StationMetrics::txFailed]==failed);
        }
    for (auto n:foreign.metrics.values) assert(!n);
    assert(total==1536 && passed==1 && failed==767);
    std::puts("Completion isolation: 1536 releases, including 768 peer completions outside station totals.");
}

static void visits(const ChannelPlan &p) {
    PeerVisit v;
    Op previous{};
    unsigned count=0;
    uint64_t slot=100;
    for (uint8_t ch : {6,44,149}) for (unsigned ms=1;ms<=16;++ms)
        for (unsigned order=0;order<2;++order) for (unsigned cancel=0;cancel<3;++cancel) {
            const PeerWindow::Budget b{slot,slot+200+1000*ms,100,100,36,ch,true,true,true};
            Op set{},remove{};
            assert(v.begin(p,b,slot,set));
            const auto id=set.token;
            assert(v.waiting() && id && !v.begin(p,b,slot,remove));
            auto cfg=reinterpret_cast<const mlan_ds_radio_cfg *>(set.request->pbuf);
            assert(cfg->param.remain_chan.channel==ch && cfg->param.remain_chan.remain_period==ms);
            assert(!v.complete(set,MLAN_STATUS_PENDING,slot) && v.waiting());
            if (count) {
                assert(set.request==previous.request && set.token!=previous.token);
                assert(!v.complete(previous,MLAN_STATUS_SUCCESS,slot) && v.waiting());
            }
            assert(!v.remove(id,slot,remove));
            if (order) assert(v.arrived(id,ch,slot+1));
            assert(!v.fits(id,ch,slot+2,1));
            if (cancel==1) {
                v.cancel(id,slot+3);
                assert(v.returning() && !v.restored(id,36,slot+4));
            }
            const auto result=test_dwell(set.request,0);
            assert(result==MLAN_STATUS_SUCCESS);
            assert(v.complete(set,result,slot+5)==(cancel!=1));
            assert(!v.complete(set,result,slot+6) && !v.waiting());
            if (!order) {
                assert(!v.fits(id,ch,slot+6,1));
                assert(v.arrived(id,ch,slot+7)==(cancel!=1));
            }
            if (cancel==2) v.cancel(id,slot+8);
            const uint32_t left=ms*1000+(order?1:7)-9;
            assert(v.fits(id,ch,slot+9,left)==!cancel);
            assert(!v.fits(id,ch,slot+9,left+1));
            assert(v.remove(id,slot+10,remove) && v.returning());
            assert(cfg->param.remain_chan.remove==1 && cfg->param.remain_chan.channel==0 &&
                   cfg->param.remain_chan.remain_period==0 &&
                   *reinterpret_cast<const t_u8 *>(&cfg->param.remain_chan.bandcfg)==0);
            assert(!v.fits(id,ch,slot+11,1));
            assert(!v.complete(set,result,slot+12) && v.waiting());
            assert(!v.restored(id,36,slot+13));
            assert(v.complete(remove,test_dwell(remove.request,0),slot+14));
            assert(!v.remove(id,slot+15,remove) && !v.restored(id,ch,slot+16));
            assert(v.restored(id,36,slot+17));
            previous=set;
            ++count;
            slot+=PeerWindow::slotUs;
        }
    std::printf("Peer handoff: %u serialized SET/remove pairs, both arrival orders and cancellation.\n",count);
}

static void receipts(const ChannelPlan &plan) {
    PeerVisit v;
    uint64_t slot=100;
    unsigned count=0;
    for (uint8_t channel : {6,44,149}) for (unsigned ms=1;ms<=16;++ms)
        for (unsigned order=0;order<2;++order) for (unsigned fault=0;fault<6;++fault) {
            const PeerWindow::Budget b{slot,slot+200+ms*1000,100,100,36,channel,true,true,true};
            Op set{},remove{},next{};
            assert(v.begin(plan,b,slot,set));
            const uint64_t id=set.token;
            const auto ack=test_dwell(set.request,0);
            assert(ack==MLAN_STATUS_SUCCESS);
            if (order) assert(v.complete(set,ack,slot+30));
            PeerWindow::Receipt rx{slot+2,slot+20,slot+60};
            switch (fault) {
            case 1: rx.earliestUs=slot; break; // not provably after SET
            case 2: rx.earliestUs=rx.latestUs+1; break;
            case 3: rx.latestUs=rx.deliveredUs+1; break;
            case 4: rx.deliveredUs=slot+101; break;
            }
            assert(!v.heard(id-1,channel,rx));
            assert(v.heard(id,fault==5 ? 36 : channel,rx)==!fault);
            if (!order) {
                assert(!v.fits(id,channel,slot+102,1));
                assert(v.complete(set,ack,slot+103)==!fault);
            }
            const auto available=ms*1000-110;
            assert(v.fits(id,channel,slot+110,available)==!fault);
            assert(!v.fits(id,channel,slot+110,available+1));
            v.cancel(id,slot+111);
            assert(!v.restored(id,36,slot+112) && !v.begin(plan,b,slot+112,next));
            assert(v.remove(id,slot+113,remove));
            assert(!v.heardHome(id,36,{slot+114,slot+115,slot+116}));
            assert(v.complete(remove,test_dwell(remove.request,0),slot+117));
            assert(!v.restored(id,36,slot+117));
            assert(!v.heardHome(id,36,{slot+117,slot+119,slot+120}));
            assert(!v.heardHome(id,36,{slot+118,slot+122,slot+121}));
            assert(!v.heardHome(id-1,36,{slot+118,slot+119,UINT64_MAX}));
            assert(!v.heardHome(id,channel,{slot+118,slot+119,slot+122}));
            assert(v.heardHome(id,36,{slot+118,slot+119,slot+123}));
            assert(!v.heardHome(id,36,{slot+118,slot+119,slot+124}));
            ++count;
            slot+=PeerWindow::slotUs;
        }
    // A callback can meet the command startup deadline but miss the
    // entire earliest dwell and even the safety margin for the return.
    const PeerWindow::Budget small{0,3101,2000,100,36,6,true,true,true};
    Op op{};
    PeerVisit late;
    assert(late.begin(plan,small,1,op));
    assert(!late.heard(op.token,6,{2,3,1102}) && late.missed());
    std::printf("Peer occupancy: %u paired receipts, with stale, uncertain and late evidence.\n",count);
}

static void transfers(const ChannelPlan &plan) {
    for (unsigned fault=0;fault<6;++fault) {
        PeerVisit v;
        Op set{},remove{};
        const PeerWindow::Budget b{0,16000,1000,2000,36,6,true,true,true};
        PeerVisit::Transfer tx{},next{};
        assert(v.begin(plan,b,1,set));
        const auto id=set.token;
        assert(!v.reserve(id,6,2,100,tx));
        assert(v.complete(set,test_dwell(set.request,0),3));
        assert(!v.reserve(id,6,4,100,tx));
        assert(v.arrived(id,6,5) && !v.reserve(id,6,6,13000,tx));
        assert(v.reserve(id,6,7,100,tx) && v.transmitting());
        assert(!v.reserve(id,6,8,50,next) && !v.remove(id,9,remove));
        assert(!v.finish({id+1,tx.serial},true,10) && v.transmitting());
        assert(v.finish(tx,true,107) && !v.transmitting());
        assert(v.reserve(id,6,110,100,next) && next.serial!=tx.serial);
        assert(!v.finish(tx,true,120) && v.transmitting());
        if (fault==1) v.cancel(id,130);
        if (fault==2) assert(v.tick(id,211) && v.returning());
        assert(!v.restored(id,36,140));
        const uint64_t end=fault==5 ? 2211 : fault>=2 && fault<=3 ? 211 : 150;
        assert(v.finish(next,fault!=4,end)==(fault==0));
        assert(!v.transmitting() && !v.finish(next,true,end));
        if (fault==5) {
            assert(v.missed() && !v.restored(id,36,end));
            assert(!v.begin(plan,b,end+1,set));
        } else {
            assert(v.returning()==(fault!=0));
            assert(v.remove(id,end+1,remove));
            assert(v.complete(remove,test_dwell(remove.request,0),end+2));
            assert(v.restored(id,36,end+3));
        }
    }
    std::puts("Peer airtime: six serialized transmit scenarios; duplicate, failed, canceled and late completions.");
}

extern "C" void test_visit(void) {
    completions();
    ChannelPlan plan{};
    plan.country[0]='U'; plan.country[1]='S';
    plan.channels[6]=plan.channels[36]=plan.channels[44]=plan.channels[149]=1;
    visits(plan);
    receipts(plan);
    const PeerWindow::Budget b{0,16000,1000,2000,36,6,true,true,true};
    for (unsigned err=0;err<13;++err) {
        PeerVisit v;
        Op set{},remove{};
        assert(v.begin(plan,b,1,set) && v.arrived(set.token,6,2));
        auto &req=*set.request;
        auto &data=*reinterpret_cast<mlan_ds_radio_cfg *>(req.pbuf);
        auto status=test_dwell(&req,!err);
        assert((status==MLAN_STATUS_SUCCESS)==bool(err));
        switch (err) {
        case 1: ++req.status_code; break;
        case 2: --req.buf_len; break;
        case 3: req.pbuf=nullptr; break;
        case 4: ++req.reserved_1; break;
        case 5: --req.data_read_written; break;
        case 6: ++data.param.remain_chan.channel; break;
        case 7: ++data.param.remain_chan.remain_period; break;
        case 8: data.param.remain_chan.remove=1; break;
        case 9: ++data.param.remain_chan.status; break;
        case 10: req.bss_index=0; break;
        case 11: data.param.remain_chan.bandcfg.chanWidth=1; break;
        case 12: ++data.sub_command; break;
        }
        assert(!v.complete(set,status,3) && v.returning() && !v.waiting());
        assert(!v.fits(set.token,6,4,1));
        if (err) {
            assert(v.remove(set.token,5,remove));
            assert(v.complete(remove,test_dwell(remove.request,0),6));
        }
        assert(v.restored(set.token,36,7)==bool(err));
        if (!err) {
            assert(!v.begin(plan,b,8,set));
            assert(!v.tick(set.token,2004) && v.missed());
        }
    }
    PeerVisit delayed;
    Op op{};
    assert(delayed.begin(plan,b,1,op));
    assert(!delayed.tick(op.token,3002) && delayed.missed() && delayed.waiting());
    assert(!delayed.complete(op,test_dwell(op.request,1),3003) && !delayed.waiting());
    assert(!delayed.begin(plan,b,3004,op));
    std::puts("Passed: 13 failed/changed completions and a missing arrival; no lease after timeout.");
    // The last case deliberately strands the adapter on its peer channel.
    transfers(plan);
}

extern "C" void test_failed_return(void) {
    ChannelPlan plan{};
    plan.country[0]='U'; plan.country[1]='S';
    plan.channels[6]=plan.channels[36]=1;
    const PeerWindow::Budget b{0,16000,1000,2000,36,6,true,true,true};
    PeerVisit refused;
    Op set{},remove{},next{};
    assert(refused.begin(plan,b,1,set));
    assert(refused.complete(set,test_dwell(set.request,0),2));
    assert(refused.arrived(set.token,6,3) && refused.remove(set.token,4,remove));
    assert(!refused.complete(set,MLAN_STATUS_SUCCESS,5) && refused.waiting());
    assert(!refused.complete(remove,test_dwell(remove.request,1),6));
    assert(!refused.waiting() && refused.missed() && !refused.returning());
    assert(!refused.tick(set.token,7));
    assert(!refused.restored(set.token,36,7));
    assert(!refused.complete(remove,MLAN_STATUS_SUCCESS,8));
    assert(!refused.begin(plan,b,9,next));
    std::puts("Peer return: stale SET and failed REMOVE cannot free a visit or start another.");
}
