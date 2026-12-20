// SPDX-License-Identifier: GPL-2.0-only
// Only the card and platform callbacks are simulated. Each request goes
// through MLAN, its PCIe framing code and the regular completion callback.
static void secondary_reply(unsigned index,unsigned fault)
{
    const unsigned shared=secondary->shared;
    unsigned slot=index>0 && index<(shared ? 4u : 2u);
    const int setting=shared && index==2;
    if (dispatch!=2) writes=0;
    if (dispatch==1) {
        adapter.data_sent=MTRUE;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    } else if (!dispatch) assert(wlan_exec_next_cmd(&adapter)==MLAN_STATUS_SUCCESS);
    assert(mapped && timer && writes==6 && adapter.curr_cmd==&node);
    assert(node.priv==adapter.priv[slot] && node.pioctl_buf==&secondary->requests[index]);
    assert(tx.data_len==20 && load16(out)==20 && load16(out+2)==MLAN_TYPE_CMD);
    assert(load16(out+4)==HostCmd_CMD_802_11_MAC_ADDRESS && load16(out+6)==16);
    assert(HostCmd_GET_BSS_TYPE(load16(out+8))==node.priv->bss_type);
    assert(!HostCmd_GET_BSS_NO(load16(out+8)));
    assert(load16(out+12)==(setting ? HostCmd_ACT_GEN_SET : HostCmd_ACT_GEN_GET));
    __builtin_memcpy(in,out,20);
    store16(in+4,HostCmd_RET_BIT|HostCmd_CMD_802_11_MAC_ADDRESS);
    if (setting) {
        assert(slot==1 && !__builtin_memcmp(out+14,secondary->local,6));
        assert(!__builtin_memcmp(node.priv->curr_addr,station.curr_addr,6));
    } else __builtin_memcpy(in+14,node.priv->curr_addr,6);
    now+=100000;
    switch (fault) {
    case 0: break;
    case 1: in[19]^=2; break;
    case 2: in[8]^=1; break;
    case 3: in[12]^=1; break;
    case 4: store16(in+10,1); break;
    case 5: node.cmd_flag|=CMD_F_CANCELED; break;
    case 6: secondary->requests[index].reserved_1^=1; break;
    case 7: now+=100000000; break;
    case 8: orchard_association_changed(&station); break;
    case 9: station.media_connected=MTRUE; break;
    case 10: adapter.scan_processing=MTRUE; break;
    case 11: adapter.radio_on=MFALSE; break;
    case 12: orchard_retire(adapter.priv[1]); break;
    case 13: orchard_secondary_cancel(secondary); break;
    default: assert(0);
    }
    assert(orchard_secondary_step(secondary,&adapter,secondary->token)==ORCHARD_PAIR_WAIT);
    adapter.cmd_sent=MFALSE;
    if (dispatch) {
        mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        assert(!adapter.mlan_processing && !adapter.cmd_resp_received && adapter.data_sent);
        if (dispatch==2 && !fault && index+1<(shared ? 5u : 3u)) {
            assert(mapped && timer && writes==6 && !locked && !secondary->notified);
            assert(secondary->completed==index+1 && secondary->issued==index+2);
            return;
        }
        adapter.data_sent=MFALSE;
    } else {
        assert(wlan_pcie_process_cmd_resp(&adapter)==MLAN_STATUS_SUCCESS);
        assert(adapter.cmd_resp_received && !card.cmdrsp_buf);
        adapter.cmd_resp_received=MFALSE;
        wlan_process_cmdresp(&adapter);
    }
    assert(writes==8 && !locked && !mapped && !timer && !adapter.curr_cmd && card.cmdrsp_buf==&rx);
    assert(!node.pioctl_buf && !node.respbuf && secondary->issued==secondary->completed);
    assert(!__builtin_memcmp(station.curr_addr,secondary->original[0],6));
    station.media_connected=MFALSE;
    adapter.scan_processing=MFALSE;
    adapter.radio_on=MTRUE;
    if (fault==12) assert(orchard_publish(adapter.priv[1]));
}

#ifdef ORCHARD_HOST_MAILBOX
#include "PeerSlot.h"
#include "PeerDeviceStatus.h"
static int secondary_notice;
static void secondary_ready(void *cookie,int ok)
{
    assert(cookie==&adapter && !locked && !mapped && !timer && !secondary_notice);
    assert(secondary->notified && !secondary->active && secondary->issued==secondary->completed);
    assert(orchard_commands_drained(&adapter,MTRUE));
    assert(secondary->verified==(unsigned)ok);
    secondary_notice=ok ? 1 : -1;
}

static void secondary_worker_cases(orchard_secondary *op,mlan_private *peer)
{
    const t_u32 old_cap=adapter.fw_cap_info,old_mask=adapter.init_para.dev_cap_mask;
    assert(!orchard_channel_hint(NULL,&adapter) && !orchard_firmware_channel_hint(NULL));
    adapter.init_para.dev_cap_mask=~(t_u32)0;
    for (unsigned i=0;i<32;++i) {
        adapter.fw_cap_info=1u<<i;
        assert(orchard_firmware_channel_hint(&adapter)==(i==15 ? ORCHARD_BIT_SET : ORCHARD_BIT_CLEAR));
    }
    adapter.fw_cap_info=~(t_u32)0;
    assert(!orchard_firmware_channel_hint(&adapter));
    adapter.fw_cap_info=0;
    assert(!orchard_firmware_channel_hint(&adapter));
    adapter.init_para.dev_cap_mask^=1u<<15;
    adapter.fw_cap_info=1u<<15;
    assert(!orchard_firmware_channel_hint(&adapter));
    adapter.init_para.dev_cap_mask=~(t_u32)0;
    dispatch=2;
    for (unsigned change=0;change<8;++change) {
        __builtin_memset(op,0,sizeof(*op));
        secondary_notice=writes=0;
        adapter.data_sent=MTRUE;
        assert(orchard_host_secondary_start(op,&adapter,secondary_ready));
        assert(!orchard_host_secondary_start(op,&adapter,secondary_ready));
        card.cmdrsp_buf=NULL;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        assert(!writes && !op->issued && !secondary_notice);
        card.cmdrsp_buf=&rx;
        switch (change) {
        case 0: orchard_secondary_cancel(op); break;
        case 1: now+=100000000; break;
        case 2: orchard_association_changed(&station); break;
        case 3: orchard_retire(peer); assert(orchard_publish(peer)); break;
        case 4: adapter.scan_processing=MTRUE; break;
        case 5: station.curr_addr[5]^=1; break;
        case 6: peer->curr_addr[5]^=1; break;
        case 7: adapter.pmoal_handle=peer; break;
        }
        if (change==7) {
            adapter.mlan_processing=MTRUE;
            assert(!orchard_secondary_worker(&adapter));
            adapter.mlan_processing=MFALSE;
            adapter.pmoal_handle=&adapter;
        } else assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        if (change==5) station.curr_addr[5]^=1;
        if (change==6) peer->curr_addr[5]^=1;
        adapter.scan_processing=MFALSE;
        assert(secondary_notice==-1 && !op->issued && !writes && !op->active);
        adapter.orchard_secondary_owner=NULL;
        adapter.data_sent=MFALSE;
    }
    unsigned requests=0,accepted=0,refused=0;
    for (unsigned shared=0;shared<2;++shared) {
        adapter.fw_cap_info=(7u<<8)|(shared<<15);
        const unsigned length=shared ? 5 : 3;
        for (unsigned stage=0;stage<length;++stage) for (unsigned fault=0;fault<=13;++fault) {
            if (!fault && stage) continue;
            __builtin_memset(op,0,sizeof(*op));
            __builtin_memcpy(peer->curr_addr,station.curr_addr,6);
            if (!shared) peer->curr_addr[5]^=1;
            secondary_notice=writes=0;
            adapter.data_sent=MTRUE;
            assert(orchard_host_secondary_start(op,&adapter,secondary_ready));
            assert(!orchard_channel_hint(op,&adapter));
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
            for (unsigned i=0;i<length;++i) {
                assert(!secondary_notice && !op->notified && op->issued==i+1);
                if (op->requests[i].bss_index==1) {
                    mlan_ioctl_req *r=&op->requests[i],copy=*r;
                    assert(!orchard_slot_request(&adapter,r));
                    adapter.mlan_processing=MTRUE;
                    assert(orchard_slot_request(&adapter,r));
                    assert(!orchard_slot_request(&adapter,&copy));
                    copy.bss_index=2;
                    assert(!orchard_slot_request(&adapter,&copy));
                    r->reserved_1^=1;
                    assert(!orchard_slot_request(&adapter,r));
                    r->reserved_1^=1;
                    if (i==2) {
                        assert(r->action==MLAN_ACT_SET);
                        ((t_u8 *)&op->bodies[i].param.mac_addr)[5]^=1;
                        assert(!orchard_slot_request(&adapter,r));
                        ((t_u8 *)&op->bodies[i].param.mac_addr)[5]^=1;
                    }
                    adapter.mlan_processing=MFALSE;
                }
                secondary_reply(i,stage==i ? fault : 0);
                ++requests;
                if (fault && stage==i) break;
            }
            assert(secondary_notice==(fault ? -1 : 1));
            assert(orchard_peer_startup(op,&adapter,station.curr_addr)==(fault ? 0u : shared+1u));
            assert(!orchard_peer_startup(op,&adapter,op->local));
            assert(!orchard_peer_startup(op,peer,NULL));
#ifdef ORCHARD_PEER_STANDBY
            orchard_peer_standby seed={0};
            assert(!orchard_read_standby(op,&adapter,peer,&seed));
            assert(!orchard_read_standby(op,peer,&adapter,&seed));
            assert(!orchard_read_standby(op,&adapter,&adapter,NULL));
            assert(orchard_read_standby(op,&adapter,&adapter,&seed)==!fault);
            if (!fault) {
                assert(orchard_standby_valid(&seed) && seed.adapter==(uintptr_t)&adapter);
                assert(!__builtin_memcmp(seed.local[0],station.curr_addr,6));
                assert(!__builtin_memcmp(seed.local[1],op->local,6));
                orchard_peer_standby reject={0};
                for (unsigned slot=0;slot<2;++slot) {
                    adapter.orchard_epoch[slot]+=2;
                    assert(!orchard_read_standby(op,&adapter,&adapter,&reject));
                    adapter.orchard_epoch[slot]-=2;
                    assert(!reject.adapter);
                }
                adapter.orchard_secondary_owner=NULL;
                assert(!orchard_read_standby(op,&adapter,&adapter,&reject) && !reject.adapter);
                adapter.orchard_secondary_owner=op;
            } else assert(!seed.adapter);
#endif
            if (!fault) {
                mlan_ds_bss body={0};
                body.sub_command=MLAN_OID_BSS_MAC_ADDR;
                mlan_ioctl_req primary={0};
                primary.req_id=MLAN_IOCTL_BSS;
                primary.action=MLAN_ACT_SET;
                primary.pbuf=(t_u8 *)&body;
                primary.buf_len=sizeof(body);
                __builtin_memcpy(&body.param.mac_addr,op->local,6);
                assert(!orchard_slot_request(&adapter,&primary));
                __builtin_memcpy(&body.param.mac_addr,op->original[0],6);
                assert(orchard_slot_request(&adapter,&primary));
            }
            assert(!orchard_channel_hint(op,NULL) && !orchard_channel_hint(op,peer));
            assert(orchard_channel_hint(op,&adapter)==(fault ? ORCHARD_BIT_UNKNOWN :
                   shared ? ORCHARD_BIT_SET : ORCHARD_BIT_CLEAR));
            orchard_secondary_cancel(op);
            assert(!orchard_channel_hint(op,&adapter));
            assert(!orchard_peer_startup(op,&adapter,NULL));
#ifdef ORCHARD_PEER_STANDBY
            assert(!orchard_read_standby(op,&adapter,&adapter,&seed));
#endif
            assert(orchard_clock_idle(&adapter) && !op->active);
            adapter.data_sent=MTRUE;
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && writes==8);
            assert(!orchard_host_secondary_start(op,&adapter,secondary_ready));
            adapter.data_sent=MFALSE;
            adapter.orchard_secondary_owner=NULL;
            if (fault) ++refused; else ++accepted;
        }
    }
    assert(requests==281 && accepted==2 && refused==104);
    adapter.fw_cap_info=old_cap;
    adapter.init_para.dev_cap_mask=old_mask;
    puts("Secondary worker: 8 preflight stops, 281 commands, 2 ready notifications, 104 refused.");
    dispatch=0;
}

/* Keep the actual startup owner alive across the simulated join. Stop
 * using the fixture's secondary callback route only after it drains. */
static orchard_secondary startup;
static void startup_before_join(unsigned shared)
{
    assert(!adapter.orchard_probe_slot && !adapter.orchard_secondary_owner);
    assert(!secondary && !mapped && !timer && orchard_clock_idle(&adapter));
    readback=NULL;
    probe=NULL;
    station.media_connected=station.port_open=MFALSE;
    __builtin_memset(&startup,0,sizeof(startup));
    secondary=&startup;
    __builtin_memcpy(adapter.priv[1]->curr_addr,station.curr_addr,6);
    if (!shared) adapter.priv[1]->curr_addr[5]^=1;
    writes=secondary_notice=0;
    dispatch=2;
    adapter.data_sent=MTRUE;
    assert(orchard_host_secondary_start(&startup,&adapter,secondary_ready));
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    for (unsigned i=0;i<(shared ? 5u : 3u);++i) secondary_reply(i,0);
    assert(secondary_notice==1 && startup.verified && !startup.active && !adapter.data_sent);
    secondary=NULL;
    writes=dispatch=0;
}

static void startup_confirm_join(void)
{
    now+=500000000; // Join need not complete inside the address command timeout.
    orchard_association_changed(&station);
    station.media_connected=station.port_open=MTRUE;
}

static void startup_for_join(unsigned shared)
{
    startup_before_join(shared);
    startup_confirm_join();
}
#endif

static void secondary_addresses(void)
{
    static orchard_secondary op;
    static mlan_private peer;
    unsigned passed=0,bad=0,count=0,sets=0;
    t_ptr token=40000;
    secondary=&op;
    peer=(mlan_private){.adapter=&adapter,.bss_index=1,.bss_type=MLAN_BSS_TYPE_WIFIDIRECT,
        .bss_role=MLAN_BSS_ROLE_STA,.frame_type=MLAN_DATA_FRAME_TYPE_ETH_II};
    peer.ops=station.ops;
    adapter.priv_num=2;
    adapter.priv[1]=&peer;
    assert(orchard_publish(&peer));
    __builtin_memcpy(peer.curr_addr,station.curr_addr,6);
    assert(orchard_secondary_step(&op,&adapter,token)==ORCHARD_PAIR_RETIRED);
    station.media_connected=MFALSE;
    assert(orchard_secondary_step(&op,&adapter,token)==ORCHARD_PAIR_RETIRED);
    station.port_open=MFALSE;
    assert(orchard_secondary_step(&op,&adapter,0)==ORCHARD_PAIR_RETIRED);
    assert(orchard_secondary_step(&op,&adapter,(t_ptr)-4)==ORCHARD_PAIR_RETIRED);
    assert(!op.issued);
    for (dispatch=0;dispatch<2;++dispatch) for (unsigned kind=0;kind<3;++kind) {
        const unsigned steps=kind ? 5 : 3;
        for (unsigned stage=0;stage<steps;++stage) for (unsigned fault=0;fault<=13;++fault) {
            if (!fault && stage) continue;
            __builtin_memset(&op,0,sizeof(op));
            station.curr_addr[0]=kind==1 ? 0 : 2;
            __builtin_memcpy(peer.curr_addr,station.curr_addr,6);
            if (!kind) peer.curr_addr[5]^=1;
            token+=5;
            for (unsigned i=0;i<steps;++i) {
                assert(orchard_secondary_step(&op,&adapter,token)==ORCHARD_PAIR_SUBMITTED);
                assert(orchard_secondary_step(&op,&adapter,token)==ORCHARD_PAIR_WAIT);
                assert(op.issued==i+1 && op.completed==i && op.shared==(kind!=0));
                if (op.requests[i].action==MLAN_ACT_SET) ++sets;
                secondary_reply(i,i==stage ? fault : 0);
                ++count;
                card.cmdrsp_buf=NULL;
                assert(orchard_secondary_step(&op,&adapter,token)==ORCHARD_PAIR_WAIT);
                card.cmdrsp_buf=&rx;
                if (fault && i==stage) break;
            }
            enum orchard_pair_state result=orchard_secondary_step(&op,&adapter,token);
            if (!fault) {
                assert(result==ORCHARD_PAIR_READY && !op.failed && op.issued==steps);
                assert(orchard_data_current(&adapter,&peer,op.epoch));
                assert(peer.curr_addr[0]==2 && peer.curr_addr[4]==(kind==2 ? 0x84 : 4));
                assert(peer.curr_addr[5]==(kind ? 5 : 4));
                ++passed;
            } else {
                assert(result==ORCHARD_PAIR_RETIRED && op.failed && op.issued==stage+1);
                ++bad;
            }
            assert(orchard_secondary_step(&op,&adapter,token)==ORCHARD_PAIR_RETIRED);
            assert(op.finished && orchard_clock_idle(&adapter));
        }
    }
    assert(count==962 && passed==6 && bad==338 && sets==160);
#ifdef ORCHARD_HOST_MAILBOX
    secondary_worker_cases(&op,&peer);
#endif
    printf("Secondary startup: %u commands, %u secondary writes, %u accepted, %u rejected; station preserved.\n",
           count,sets,passed,bad);
    orchard_retire(&peer);
    adapter.priv_num=1;
    adapter.priv[1]=NULL;
    station.curr_addr[0]=2;
    station.media_connected=MTRUE;
    station.port_open=MTRUE;
    secondary=NULL;
}
