// SPDX-License-Identifier: GPL-2.0-only
// Exercise the real MLAN IOCTL and PCIe command path with a simulated card.
enum identity_fault {
    Matching, Changed, OtherPort, BadTag, WrongAction, BadToken, Aborted, Reconnected,
    Expired, LostPower, LateScan, Malformed, FailedCommand, RetiredPeer, NumIdentityFaults
};

static void identity_reply(unsigned slot,enum identity_fault fault)
{
    assert(!mapped && !locked && !timer && !adapter.curr_cmd);
    writes=0;
    if (dispatch) {
        adapter.data_sent=MTRUE;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    } else assert(wlan_exec_next_cmd(&adapter)==MLAN_STATUS_SUCCESS);
    assert(writes==6 && mapped && timer && adapter.curr_cmd==&node);
    assert(node.priv==adapter.priv[slot] && node.pioctl_buf==&readback->req[readback->issued-1]);
    assert(tx.data_len==20 && load16(out)==20 && load16(out+2)==MLAN_TYPE_CMD);
    assert(load16(out+4)==HostCmd_CMD_802_11_MAC_ADDRESS && load16(out+6)==16);
    assert(HostCmd_GET_BSS_TYPE(load16(out+8))==node.priv->bss_type);
    assert(!HostCmd_GET_BSS_NO(load16(out+8)) && load16(out+12)==HostCmd_ACT_GEN_GET);
    __builtin_memcpy(in,out,20);
    store16(in+4,HostCmd_RET_BIT|HostCmd_CMD_802_11_MAC_ADDRESS);
    __builtin_memcpy(in+14,readback->local[slot],6);
    now+=100000;
    switch (fault) {
    case Matching: break;
    case Changed: in[19]^=128; break;
    case OtherPort: __builtin_memcpy(in+14,readback->local[!slot],6); break;
    case BadTag: in[8]^=1; break;
    case WrongAction: in[12]^=1; break;
    case BadToken: readback->req[readback->issued-1].reserved_1^=1; break;
    case Aborted: node.cmd_flag|=CMD_F_CANCELED; break;
    case Reconnected: orchard_association_changed(&station); break;
    case Expired: now+=100000000; break;
    case LostPower: adapter.radio_on=MFALSE; break;
    case LateScan: adapter.scan_processing=MTRUE; break;
    case Malformed: store16(in,19); break;
    case FailedCommand: store16(in+10,1); break;
    case RetiredPeer: orchard_retire(adapter.priv[1]); break;
    default: assert(0);
    }
    if (probe) assert(orchard_probe_step(probe,&adapter,readback->token)==ORCHARD_PAIR_WAIT);
    else assert(orchard_identity_step(readback,&adapter,readback->token)==ORCHARD_PAIR_WAIT);
    adapter.cmd_sent=MFALSE;
    if (dispatch) {
        mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        assert(!adapter.mlan_processing && !adapter.cmd_resp_received && adapter.data_sent);
        adapter.data_sent=MFALSE;
    } else {
        assert(wlan_pcie_process_cmd_resp(&adapter)==MLAN_STATUS_SUCCESS);
        assert(adapter.cmd_resp_received && !card.cmdrsp_buf);
        adapter.cmd_resp_received=MFALSE;
        wlan_process_cmdresp(&adapter);
    }
    assert(writes==8 && !locked && !mapped && !timer && !adapter.curr_cmd && card.cmdrsp_buf==&rx);
    assert(!node.pioctl_buf && !node.respbuf && readback->issued==readback->completed);
    assert(!__builtin_memcmp(readback->local[0],station.curr_addr,6));
    assert(!__builtin_memcmp(readback->local[1],adapter.priv[1]->curr_addr,6));
    if (fault==RetiredPeer) assert(orchard_publish(adapter.priv[1]));
    adapter.radio_on=MTRUE;
    adapter.scan_processing=MFALSE;
}

static void mailbox_returns(void)
{
    static orchard_probe slot;
    unsigned good=0,bad=0,requests=0;
    t_ptr token=20000;
    for (dispatch=0;dispatch<2;++dispatch) for (unsigned stage=0;stage<3;++stage)
        for (unsigned fault=0;fault<NumIdentityFaults+3;++fault) {
            __builtin_memset(&slot,0,sizeof(slot));
            probe=&slot;
            readback=&slot.reads;
            token+=3;
#ifdef ORCHARD_HOST_MAILBOX
            assert(orchard_host_probe_bind(probe));
#else
            assert(orchard_probe_bind(probe));
#endif
            assert(!orchard_probe_bind(probe));
            for (unsigned i=0;i<3;++i) {
                assert(orchard_probe_step(probe,&adapter,token)==ORCHARD_PAIR_SUBMITTED);
                assert(orchard_probe_step(probe,&adapter,token)==ORCHARD_PAIR_WAIT);
                const unsigned action=stage==i ? fault : 0;
                orchard_mailbox *box=&probe->box;
                assert(orchard_mailbox_complete(box,&adapter,&readback->req[(i+1)%3],
                                                 MLAN_STATUS_SUCCESS)==ORCHARD_STALE);
                if (action==NumIdentityFaults) orchard_mailbox_cancel(box);
                if (action==NumIdentityFaults+1) {
                    assert(orchard_mailbox_complete(box,NULL,&readback->req[i],
                                                     MLAN_STATUS_SUCCESS)==ORCHARD_STALE);
                    assert(orchard_probe_step(probe,&adapter,token)==ORCHARD_PAIR_WAIT);
                }
                identity_reply(i&1,action<NumIdentityFaults ? (enum identity_fault)action : Matching);
                ++requests;
                if (action==NumIdentityFaults+2) orchard_mailbox_cancel(box);
                /* Callback return is not transport cleanup. */
                card.cmdrsp_buf=NULL;
                assert(orchard_probe_step(probe,&adapter,token)==ORCHARD_PAIR_WAIT);
                card.cmdrsp_buf=&rx;
                if (action) break;
            }
            enum orchard_pair_state final=orchard_probe_step(probe,&adapter,token);
            if (fault) {
                assert(final==ORCHARD_PAIR_RETIRED && readback->completed==stage+1);
                ++bad;
            } else {
                assert(final==ORCHARD_PAIR_READY && readback->completed==3);
                ++good;
            }
            assert(orchard_probe_step(probe,&adapter,token)==ORCHARD_PAIR_RETIRED);
            assert(orchard_clock_idle(&adapter) && !probe->box.active);
        }
    assert(good==6 && bad==96 && requests==210);
    probe=NULL;
    readback=NULL;
    puts("Passed: peer callback handoff, 210 MAC reads, 6 drained triples and 96 rejected attempts.");
}

static void addresses(void)
{
    static mlan_private peer;
    static orchard_identity op;
    assert(!pair && !pending && orchard_clock_idle(&adapter));
    assert(orchard_identity_step(&op,&adapter,1)==ORCHARD_PAIR_RETIRED);
    adapter.priv_num=2;
    adapter.priv[1]=&peer;
    peer=(mlan_private){.adapter=&adapter,.bss_index=1,.bss_type=MLAN_BSS_TYPE_WIFIDIRECT,
        .bss_role=MLAN_BSS_ROLE_STA,.frame_type=MLAN_DATA_FRAME_TYPE_ETH_II};
    peer.ops=station.ops;
    assert(orchard_publish(&peer));
    __builtin_memcpy(peer.curr_addr,station.curr_addr,6);
    assert(orchard_identity_step(&op,&adapter,1)==ORCHARD_PAIR_RETIRED && !op.issued);
    peer.curr_addr[5]^=1;
    readback=&op;
    unsigned bad=0,ok=0,completed_gets=0;
    t_ptr token=10000;
    for (dispatch=0;dispatch<2;++dispatch) for (unsigned stage=0;stage<3;++stage)
        for (unsigned fault=0;fault<NumIdentityFaults;++fault) {
            __builtin_memset(&op,0,sizeof(op));
            token+=3;
            assert(orchard_identity_step(&op,&adapter,0)==ORCHARD_PAIR_RETIRED);
            assert(orchard_identity_step(&op,&adapter,(t_ptr)-2)==ORCHARD_PAIR_RETIRED);
            for (unsigned i=0;i<3;++i) {
                assert(orchard_identity_step(&op,&adapter,token)==ORCHARD_PAIR_SUBMITTED);
                assert(orchard_identity_step(&op,&adapter,token)==ORCHARD_PAIR_WAIT);
                assert(op.issued==i+1 && op.completed==i);
                assert(!orchard_identity_completed(&op,&adapter,&op.req[(i+1)%3],MLAN_STATUS_FAILURE));
                identity_reply(i&1,i==stage ? (enum identity_fault)fault : Matching);
                ++completed_gets;
                if (fault && i==stage) break;
            }
            enum orchard_pair_state final=orchard_identity_step(&op,&adapter,token);
            if (fault) {
                assert(final==ORCHARD_PAIR_RETIRED && op.discard && op.completed==stage+1);
                ++bad;
            } else {
                assert(final==ORCHARD_PAIR_READY && op.completed==3 && !op.discard);
                orchard_association_changed(&station);
                assert(orchard_identity_step(&op,&adapter,token)==ORCHARD_PAIR_RETIRED);
                ++ok;
            }
            assert(orchard_clock_idle(&adapter));
        }
    assert(ok==6 && bad==78 && completed_gets==174);
    mailbox_returns();
    readback=NULL;
    orchard_retire(&peer);
    adapter.priv[1]=NULL;
    adapter.priv_num=1;
    puts("Passed: 174 read-only MAC commands, 6 matching triples and 78 refused attempts; station preserved.");
}
