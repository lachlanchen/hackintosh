// SPDX-License-Identifier: GPL-2.0-only
// The channel and two registrations come from the prediction test. No
// test here changes either station filter, creates an ifnet or uses RF.
static const t_u8 group_mdns[]={0x33,0x33,0,0,0,251};
static orchard_group_io *groups_active;
static unsigned group_replies;
extern uint64_t peer_handoff_groups(t_u64,const orchard_groups *);

static mlan_status groups_done(t_void *ctx,pmlan_ioctl_req request,mlan_status status)
{
    orchard_group_io *io=groups_active;
    assert(ctx==&adapter && locked && !mapped && !timer && !card.cmdrsp_buf);
    assert(io && io->issued && request==&io->slots[io->issued-1]);
    assert(!orchard_group_complete(io,&overlap.request,status));
    const unsigned phase=io->phase;
    assert(orchard_group_complete(io,request,MLAN_STATUS_PENDING) && io->phase==phase);
    if (io->issued>1) {
        assert(orchard_group_complete(io,&io->slots[io->issued-2],status));
        assert(io->phase==phase);
    }
    assert(orchard_group_complete(io,request,status));
    const unsigned retired=io->phase;
    assert(retired==OrchardGroupDone || retired==OrchardGroupFailed);
    assert(orchard_group_complete(io,request,MLAN_STATUS_SUCCESS) && io->phase==retired);
    ++group_replies;
    return MLAN_STATUS_SUCCESS;
}

static uint64_t groups_offer(orchard_group_io *io,unsigned count)
{
    orchard_groups list={0};
    assert(count<=OrchardGroupLimit);
    for (unsigned i=0;i<count;++i) {
        t_u8 address[6]={0x33,0x33,0,0,0,i ? (t_u8)i : 251};
        assert(orchard_group_record(&list,address));
    }
    const uint64_t rev=peer_handoff_groups(now,&list);
    assert(rev && orchard_group_fresh(&io->queue,rev));
    assert(!orchard_group_admits(&io->queue,group_mdns));
    return rev;
}

static void groups_exchange(orchard_group_io *io,unsigned count,unsigned fault)
{
    const unsigned before=group_replies;
    const uint64_t rev=groups_offer(io,count);
    writes=0;
    assert(!adapter.data_sent && !adapter.mlan_processing);
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    assert(mapped && timer && writes==6 && adapter.curr_cmd==&node);
    assert(node.priv==adapter.priv[1] && io->phase==OrchardGroupIssued && io->issued==before+1);
    assert(node.pioctl_buf==&io->slots[before] && io->sending.revision==rev);
    assert(load16(out)==208 && tx.data_len==208 && load16(out+2)==MLAN_TYPE_CMD);
    assert(load16(out+4)==HostCmd_CMD_MAC_MULTICAST_ADR && load16(out+6)==204);
    assert(HostCmd_GET_BSS_TYPE(load16(out+8))==MLAN_BSS_TYPE_WIFIDIRECT);
    assert(!HostCmd_GET_BSS_NO(load16(out+8)) && load16(out+12)==HostCmd_ACT_GEN_SET);
    assert(load16(out+14)==count && !__builtin_memcmp(out+16,io->sending.entries.mac,192));
    __builtin_memcpy(in,out,208);
    store16(in+4,HostCmd_RET_BIT|HostCmd_CMD_MAC_MULTICAST_ADR);
    switch (fault) {
    case 0: break;
    case 1: in[8]^=1; break;                    // transaction
    case 2: in[9]^=0x20; break;                 // wrong BSS
    case 3: in[12]^=1; break;                   // action
    case 4: in[14]^=1; break;                   // count
    case 5: in[21]^=1; break;                   // address
    case 6: in[207]^=1; break;                  // nonzero tail
    case 7: store16(in,16); store16(in+6,12); break;
    case 8: store16(in+10,1); break;
    case 9: io->slots[before].reserved_1^=1; break;
    case 10: io->slots[before].bss_index=0; break;
    case 11: io->body.list.mode=MLAN_ALL_MULTI_MODE; break;
    case 12: io->body.list.mac_list[0][3]=1; break;
    case 13: io->probe^=1; break;
    case 14: io->started_ns=now+1; break;
    case 15: io->started_ns=now-100000000; break;
    case 16: node.orchard_association^=1; break;
    case 17: node.orchard_cmd[1]^=1; break;
    case 18: assert(orchard_group_notice(&io->queue)>rev); break;
    default: assert(0);
    }
    adapter.cmd_sent=MFALSE;
    mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
    assert(writes==8 && !locked && !mapped && !timer && !adapter.curr_cmd && card.cmdrsp_buf==&rx);
    assert(!node.pioctl_buf && !node.respbuf && io->phase==OrchardGroupOff && group_replies==before+1);
    assert((io->queue.applied.revision==rev)==!fault);
    assert(orchard_group_admits(&io->queue,group_mdns)==(!fault && count));
}

static void check_groups(orchard_probe *p)
{
    const mlan_callbacks old=adapter.callbacks;
    mlan_private *peer=adapter.priv[1];
    const t_u32 first=station.curr_pkt_filter,second=peer->curr_pkt_filter;
    orchard_group_io *io=groups_active=&p->groups;
    adapter.callbacks.moal_ioctl_complete=groups_done;
    adapter.callbacks.moal_map_memory=map_cmd;
    adapter.callbacks.moal_unmap_memory=unmap_cmd;
    adapter.callbacks.moal_write_reg=register_sink;
    assert(!io->issued && !io->phase && !group_replies);
    adapter.mlan_processing=MTRUE;
    const uint64_t first_notice=groups_offer(io,1);
#define REFUSE_GROUP(field,bad) do { \
    __typeof__(field) value=(field); (field)=(bad); \
    assert(!orchard_group_worker(&adapter) && !io->issued && !io->sending.revision && !locked); \
    (field)=value; \
} while(0)
    REFUSE_GROUP(adapter.data_sent,MTRUE);
    REFUSE_GROUP(adapter.scan_processing,MTRUE);
    REFUSE_GROUP(adapter.ps_state,PS_STATE_SLEEP);
    REFUSE_GROUP(adapter.orchard_rx_due,1);
    REFUSE_GROUP(adapter.cmd_sent,MTRUE);
    REFUSE_GROUP(station.port_open,MFALSE);
    REFUSE_GROUP(station.wmm.tx_pkts_queued.value,1);
    REFUSE_GROUP(station.curr_bss_params.bss_descriptor.channel,149);
    REFUSE_GROUP(station.curr_bss_params.bss_descriptor.mac_address[5],
                 station.curr_bss_params.bss_descriptor.mac_address[5]^1);
    REFUSE_GROUP(peer->port_open,MTRUE);
    REFUSE_GROUP(peer->media_connected,MTRUE);
    REFUSE_GROUP(peer->curr_pkt_filter,HostCmd_ACT_MAC_PROMISCUOUS_ENABLE);
    REFUSE_GROUP(peer->curr_pkt_filter,HostCmd_ACT_MAC_ALL_MULTICAST_ENABLE);
    REFUSE_GROUP(p->box.cancelled,1);
#undef REFUSE_GROUP
    adapter.mlan_processing=MFALSE;
    assert(orchard_group_fresh(&io->queue,first_notice));
    groups_exchange(io,OrchardGroupLimit,0);
    groups_exchange(io,0,0);
    for (unsigned fault=1;fault<=18;++fault) groups_exchange(io,1,fault);
    groups_exchange(io,1,0);
    assert(station.curr_pkt_filter==first && peer->curr_pkt_filter==second);
    assert(group_replies==21 && io->issued==21 && !adapter.data_sent && !locked);
    adapter.callbacks=old;
    groups_active=NULL;
    puts("Peer groups: 14 preflight refusals, 18 rejected replies, full list, explicit removal, mDNS.");
}
