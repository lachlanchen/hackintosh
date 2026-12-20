// SPDX-License-Identifier: GPL-2.0-only
#include "peer_station_primary.h"
/* Shared PCIe register sink, MLAN callbacks and genuine startup sequence
 * from peer_radio.c. Only the physical bus and firmware are stand-ins. */
#if !defined(ORCHARD_SLOT_REHEARSAL) || !defined(ORCHARD_PEER_POLICY)
#error "Require both device slot checks and the private policy worker"
#endif

static void policy_start_mode(unsigned shared,unsigned measure)
{
    static mlan_private peer;
    assert(!locked && !timer && !mapped);
    __builtin_memset(&adapter,0,sizeof(adapter));
    __builtin_memset(&node,0,sizeof(node));
    __builtin_memset(&card,0,sizeof(card));
    __builtin_memset(&rx,0,sizeof(rx));
    __builtin_memset(&tx,0,sizeof(tx));
    init();
    peer=(mlan_private){.adapter=&adapter,.bss_index=1,.bss_type=MLAN_BSS_TYPE_WIFIDIRECT,
        .bss_role=MLAN_BSS_ROLE_STA,.frame_type=MLAN_DATA_FRAME_TYPE_ETH_II};
    peer.ops=station.ops;
    adapter.priv_num=2;
    adapter.priv[1]=&peer;
    adapter.init_para.dev_cap_mask=adapter.fw_cap_info=1u<<15;
    assert(orchard_publish(&peer));
    station.curr_bss_params.bss_descriptor.channel=TestStationHome;
    startup_for_join(shared);
    assert(orchard_channel_hint(&startup,&adapter)==ORCHARD_BIT_SET);
    assert(orchard_host_policy_phase(&adapter)==ORCHARD_POLICY_IDLE);
    adapter.data_sent=MTRUE;
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    assert(!adapter.curr_cmd && !writes && !locked && !mapped && !timer);
    assert(!orchard_host_policy_arm(&adapter,0));
    assert(!orchard_host_policy_arm(NULL,now));
#ifdef ORCHARD_CHANNEL_MAP
    if (measure)
        assert(orchard_host_sample_arm(&adapter,now));
    else
#else
    assert(!measure);
#endif
        assert(orchard_host_policy_arm(&adapter,now));
#ifdef ORCHARD_CHANNEL_MAP
    assert(adapter.orchard_policy.measure==measure);
    assert(!orchard_host_sample_arm(&adapter,now+1));
    assert(adapter.orchard_policy.measure==measure);
#endif
    assert(!orchard_host_policy_arm(&adapter,now+1));
    assert(!orchard_host_policy_return(&adapter,&overlap.request,MLAN_STATUS_SUCCESS));
    assert(orchard_host_policy_phase(&adapter)==ORCHARD_POLICY_REQUESTED);
}

static void policy_start(unsigned shared) { policy_start_mode(shared,0); }

static void policy_queue(unsigned fault)
{
    const t_u16 value=fault&1;
    const int before=completions;
    adapter.mc_policy=!value;
    now+=100000;
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    assert(orchard_host_policy_phase(&adapter)==ORCHARD_POLICY_PENDING);
    assert(!locked && mapped && timer && writes==6 && adapter.curr_cmd==&node);
    assert(node.priv==&station && node.pioctl_buf==&adapter.orchard_policy.request);
    assert(tx.data_len==16 && load16(out)==16 && load16(out+2)==MLAN_TYPE_CMD);
    assert(load16(out+4)==HostCmd_CMD_MULTI_CHAN_POLICY && load16(out+6)==12);
    assert(!HostCmd_GET_BSS_TYPE(load16(out+8)) && !HostCmd_GET_BSS_NO(load16(out+8)));
    assert(!load16(out+10) && load16(out+12)==HostCmd_ACT_GEN_GET && !load16(out+14));
    __builtin_memcpy(in,out,16);
    store16(in+4,HostCmd_RET_BIT|HostCmd_CMD_MULTI_CHAN_POLICY);
    store16(in+14,value);
    now+=100000;
    switch (fault) {
        case 0: case 1: break;
        case 2: store16(in+14,2); break;
        case 3: in[8]^=1; break;
        case 4: store16(in+12,HostCmd_ACT_GEN_SET); break;
        case 5: store16(in,15); break;
        case 6: store16(in+10,1); break;
        case 7: node.cmd_flag|=CMD_F_CANCELED; break;
        case 8: orchard_association_changed(&station); break;
        case 9: orchard_secondary_cancel(&startup); break;
        case 10: adapter.scan_processing=MTRUE; break;
        case 11: adapter.fw_cap_info=0; break;
        case 12: now+=249900000; break;
        case 13: station.curr_bss_params.bss_descriptor.channel=40; break;
        case 14: station.curr_bss_params.bss_descriptor.mac_address[1]^=1; break;
        case 15: adapter.priv[1]->curr_addr[1]^=1; break;
        case 16: orchard_retire(adapter.priv[1]); break;
        case 17: orchard_host_policy_return(&adapter,&adapter.orchard_policy.request,
                                            MLAN_STATUS_FAILURE); break;
        default: assert(0);
    }
    adapter.cmd_sent=MFALSE;
    mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
    assert(!adapter.mlan_processing && !adapter.cmd_resp_received && adapter.data_sent);
#ifdef ORCHARD_CHANNEL_MAP
    if (sample_clock_moves) {
        assert(adapter.orchard_policy.measure && fault<2 && completions==before+1 && !locked);
        assert(adapter.mc_policy==!value && adapter.curr_cmd==&node && writes==6 && mapped && timer);
        assert(orchard_host_policy_phase(&adapter)==(value ? ORCHARD_POLICY_ENABLED : ORCHARD_POLICY_DISABLED));
        return;
    }
#endif
    assert(!locked && !timer && !mapped && completions==before+1 && writes==8);
    assert(!adapter.curr_cmd && card.cmdrsp_buf==&rx && !node.pioctl_buf && !node.respbuf);
    const unsigned expected=fault>1 ? ORCHARD_POLICY_REFUSED :
        value ? ORCHARD_POLICY_ENABLED : ORCHARD_POLICY_DISABLED;
    assert(orchard_host_policy_phase(&adapter)==expected);
#ifdef ORCHARD_CHANNEL_MAP
    assert((adapter.orchard_policy.receipts!=0)==(fault<=1));
#endif
    assert(!orchard_host_policy_arm(&adapter,now));
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    assert(adapter.mc_policy==!value && writes==8 && completions==before+1 && !mapped);
    assert(orchard_host_policy_phase(&adapter)==expected);
}

#ifdef ORCHARD_CHANNEL_MAP
#include "peer_channel_map.inc"
#include "peer_station_sample.inc"
#endif
#ifdef ORCHARD_VISIT_REHEARSAL
#include "peer_visit_queue.inc"
#endif

int main(void)
{
    now=1000000;
    for (unsigned shared=0;shared<2;++shared) {
        for (unsigned stop=0;stop<7+TestBusyHomes;++stop) {
            policy_start(shared);
            switch (stop) {
                case 0: orchard_secondary_cancel(&startup); break;
                case 1: adapter.fw_cap_info=0; break;
                case 2: adapter.init_para.dev_cap_mask=0; break;
                case 3: adapter.scan_processing=MTRUE; break;
                case 4: adapter.remain_on_channel=MTRUE; break;
                case 5: now+=3000000000ULL; break;
                case 6: --now; break;
                case 7: station.curr_bss_params.bss_descriptor.channel=6; break;
                case 8: station.curr_bss_params.bss_descriptor.channel=44; break;
                case 9: station.curr_bss_params.bss_descriptor.channel=149; break;
                case 10: station.curr_bss_params.bss_descriptor.channel=36; break;
            }
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
            assert(orchard_host_policy_phase(&adapter)==ORCHARD_POLICY_REFUSED);
            assert(!adapter.curr_cmd && !writes && !locked && !mapped && !timer && !adapter.mc_policy);
        }
        for (unsigned fault=0;fault<18;++fault) {
            policy_start(shared);
            policy_queue(fault);
        }
    }
    assert(completions==36);
#ifdef ORCHARD_VISIT_REHEARSAL
    visit_queues();
#endif
#ifdef ORCHARD_CHANNEL_MAP
    map_queues();
    sample_station_clock();
#endif
    printf("DRCS queues: both startup paths, %u preflight stops, 4 valid GETs, 32 failures, no policy writes.\n",
           2u*(7+TestBusyHomes));
    return 0;
}
