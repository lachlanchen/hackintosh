// SPDX-License-Identifier: GPL-2.0-only
// Emulate only the firmware reply. The chip command, request selection,
// PCIe transfer, completion and next worker step all run in MLAN.
static unsigned action_replies;

static mlan_status action_done(t_void *ctx,pmlan_ioctl_req r,mlan_status status)
{
    orchard_action_io *io=filtering;
    assert(ctx==&adapter && locked && !mapped && !timer && !card.cmdrsp_buf && io);
    const unsigned n=io->step;
    assert(n<OrchardActionSteps && r==&io->slots[n]);
    assert(!orchard_action_complete(io,&overlap.request,status));
    const unsigned pending=io->phase;
    for (unsigned i=0;i<OrchardActionSteps;++i) {
        if (n!=i) assert(orchard_action_complete(io,&io->slots[i],MLAN_STATUS_SUCCESS));
        assert(io->phase==pending);
    }
    assert(orchard_action_complete(io,r,MLAN_STATUS_PENDING) && io->phase==pending);
    assert(orchard_action_complete(io,r,status));
    const unsigned retired=io->phase;
    assert(retired==orchard_action_state(n,OrchardActionDone) ||
           retired==orchard_action_state(n,OrchardActionFailed));
    assert(orchard_action_complete(io,r,MLAN_STATUS_SUCCESS) && io->phase==retired);
    ++action_replies;
    return MLAN_STATUS_SUCCESS;
}

static void action_exchange(unsigned step,unsigned fault)
{
    orchard_action_io *io=filtering;
    assert(io && io->step==step && io->phase==orchard_action_state(step,OrchardActionSent));
    assert(mapped && timer && writes==6 && adapter.curr_cmd==&node);
    assert(node.priv==adapter.priv[1] && node.pioctl_buf==&io->slots[step]);
    assert(tx.data_len==18 && load16(out)==18 && load16(out+2)==MLAN_TYPE_CMD);
    assert(load16(out+4)==HostCmd_CMD_RX_MGMT_IND && load16(out+6)==14);
    assert(HostCmd_GET_BSS_TYPE(load16(out+8))==MLAN_BSS_TYPE_WIFIDIRECT);
    assert(!HostCmd_GET_BSS_NO(load16(out+8)) && !load16(out+10));
    assert(load16(out+12)==(step==1 || step==4 ? HostCmd_ACT_GEN_SET : HostCmd_ACT_GEN_GET));
    assert(load16(out+14)==(step==1 ? 0x2000 : 0) && !load16(out+16));
    __builtin_memcpy(in,out,18);
    store16(in+4,HostCmd_RET_BIT|HostCmd_CMD_RX_MGMT_IND);
    store16(in+14,step>=1 && step<=3 ? 0x2000 : 0);
    switch (fault) {
    case 0: break;
    case 1: in[8]^=1; break;
    case 2: in[9]^=0x20; break;
    case 3: in[12]^=1; break;
    case 4: in[14]^=1; break;
    case 5: in[17]^=1; break;
    case 6: store16(in,16); store16(in+6,12); break;
    case 7: store16(in+10,1); break;
    case 8: io->slots[step].reserved_1^=1; break;
    case 9: io->slots[step].bss_index=0; break;
    case 10: io->body[step].mask^=2; break;
    case 11: node.orchard_association^=1; break;
    case 12: node.orchard_cmd[1]^=1; break;
    case 13: out[17]^=1; break;
    case 14: io->body[step].sub_command^=1; break;
    case 15: io->slots[step].buf_len_needed=sizeof(mlan_ds_misc_cfg); break;
    case 16: io->slots[step].data_read_written=4; break;
    default: assert(0);
    }
    const unsigned replies=action_replies;
    const orchard_action_body sent=io->body[step];
    adapter.cmd_sent=MFALSE;
    mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
    assert(!locked && action_replies==replies+1);
    assert(!__builtin_memcmp(&io->body[step],&sent,sizeof(sent)));
    for (unsigned i=step+1;i<OrchardActionSteps;++i) {
        if (!io->slots[i].pbuf) assert(!io->body[i].sub_command && !io->body[i].mask);
    }
    assert(!adapter.priv[1]->mgmt_frame_passthru_mask);
}

static void action_start(orchard_probe *p)
{
    assert(!filtering && !mapped && !timer && !locked && !adapter.curr_cmd && !adapter.data_sent);
    filtering=&p->prediction.filter;
    prediction_commands();
    adapter.callbacks.moal_ioctl_complete=action_done;
    adapter.callbacks.moal_send_packet_complete=dispatch_done;
    prepare_dispatch_queues();
    writes=0;
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked);
}

static void action_end(mlan_callbacks callbacks,unsigned expected)
{
    assert(writes==expected);
    assert(!locked && !mapped && !timer && !adapter.curr_cmd && card.cmdrsp_buf==&rx);
    assert(!node.pioctl_buf && !node.respbuf);
    for (unsigned i=0;i<RingSize;++i) {
        assert(!card.tx_buf_list[i] && !peer_tx.ring[i].paddr);
        card.txbd_ring[i]=NULL;
    }
    adapter.callbacks=callbacks;
    filtering=NULL;
}

static void action_filter(orchard_probe *p,int opening)
{
    const mlan_callbacks saved=adapter.callbacks;
    const unsigned before=action_replies;
    const t_u32 primary=station.mgmt_frame_passthru_mask;
    orchard_prediction *s=&p->prediction;
    action_start(p);
    if (opening>0) {
        action_exchange(OrchardActionBaseline,0);
        action_exchange(OrchardActionInstall,0);
        action_exchange(OrchardActionInspect,0);
        assert(s->target.phase==(s->bracketed ? OrchardPredictLead : OrchardPredictListening));
        assert(filtering->phase==OrchardActionOpen);
    } else {
        action_exchange(OrchardActionRemove,0);
        action_exchange(OrchardActionVerify,0);
        assert(s->target.phase==(opening<0 ? OrchardPredictRetired : OrchardPredictMeasured));
        assert(filtering->phase==OrchardActionReleased && !filtering->window);
    }
    assert(primary==station.mgmt_frame_passthru_mask && action_replies==before+(opening>0 ? 3 : 2));
    action_end(saved,8);
}

extern int peer_gate_clock(orchard_probe *second,unsigned interrupt);
extern void peer_gate_observation(orchard_probe *,t_u64,unsigned);

static void observation_failures(orchard_probe *first,orchard_probe *p)
{
    const unsigned mask=station.mgmt_frame_passthru_mask;
    for (unsigned n=1;n<=17;++n) {
        adapter.orchard_aw=(orchard_aw_state){0};
        predict_identity(first,p,300+n,0);
        orchard_prediction *s=&p->prediction;
        peer_gate_observation(p,now,n);
        assert(s->target.phase==(n<13 ? OrchardPredictOff : OrchardPredictQueued));
        if (n==14) now=p->result.requested_ns+100000000;
        if (n==15) --now;
        if (n==16) s->worst_ns=0;
        if (n==17) orchard_mailbox_cancel(&p->box);
        const mlan_callbacks saved=adapter.callbacks;
        action_start(p);
        assert(s->target.phase==(n<13 ? OrchardPredictOff : OrchardPredictRetired));
        assert(!filtering->window && !filtering->probe && !filtering->slots[0].pbuf);
        assert(station.mgmt_frame_passthru_mask==mask && !adapter.priv[1]->mgmt_frame_passthru_mask);
        action_end(saved,0);
        orchard_aw_disconnected(&adapter.orchard_aw);
        adapter.orchard_probe_slot=NULL;
        adapter.orchard_secondary_owner=NULL;
    }
    puts("Peer observation: 17 gate and worker interruptions. Zero firmware writes.");
}

static void action_failures(orchard_probe *first,orchard_probe *p)
{
    const unsigned primary=station.mgmt_frame_passthru_mask;
    for (unsigned n=0;n<OrchardActionSteps;++n) for (unsigned fault=1;fault<=16;++fault) {
        adapter.orchard_aw=(orchard_aw_state){0};
        predict_identity(first,p,100+16*n+fault,0);
        orchard_peer_binding link={.remote={2,8,0,0,0,2},.channel=44,.association=p->link};
        __builtin_memcpy(link.epoch,p->generation,sizeof(link.epoch));
        __builtin_memcpy(link.local,p->result.local[1],6);
        assert(orchard_predict_begin(&adapter,&link,100,100000));
        orchard_prediction *s=&p->prediction;
        const mlan_callbacks saved=adapter.callbacks;
        action_start(p);
        action_exchange(OrchardActionBaseline,n==OrchardActionBaseline ? fault : 0);
        if (n>=OrchardActionInstall)
            action_exchange(OrchardActionInstall,n==OrchardActionInstall ? fault : 0);
        if (n>=OrchardActionInspect)
            action_exchange(OrchardActionInspect,n==OrchardActionInspect ? fault :
                            n==OrchardActionRecover ? 1 : 0);
        if (n>=OrchardActionInstall && n<=OrchardActionRecover) {
            assert(s->target.phase==OrchardPredictRetired);
            action_exchange(OrchardActionRecover,n==OrchardActionRecover ? fault : 0);
        }
        if (n>=OrchardActionRemove) {
            assert(s->target.phase==OrchardPredictListening && filtering->window==1);
            orchard_aw_disconnected(&adapter.orchard_aw);
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked);
        }
        const int recovered=n==OrchardActionInstall || n==OrchardActionInspect;
        if (recovered || n>=OrchardActionRemove) {
            action_exchange(OrchardActionRemove,n==OrchardActionRemove ? fault : 0);
            action_exchange(OrchardActionVerify,n==OrchardActionVerify ? fault : 0);
        }
        assert(s->target.phase==OrchardPredictRetired && !filtering->window);
        assert(filtering->phase==((recovered || n==OrchardActionRemove) ?
                                   OrchardActionReleased : OrchardActionUncertain));
        assert(!peer_gate_clock(p,0) && station.mgmt_frame_passthru_mask==primary);
        action_end(saved,8);
        orchard_aw_disconnected(&adapter.orchard_aw);
        adapter.orchard_probe_slot=NULL;
        adapter.orchard_secondary_owner=NULL;
    }
}

static void action_cancel(orchard_probe *first,orchard_probe *p)
{
    for (unsigned n=0;n<8;++n) {
        adapter.orchard_aw=(orchard_aw_state){0};
        predict_identity(first,p,200+n,0);
        orchard_peer_binding link={.remote={2,8,0,0,0,2},.channel=44,.association=p->link};
        __builtin_memcpy(link.epoch,p->generation,sizeof(link.epoch));
        __builtin_memcpy(link.local,p->result.local[1],6);
        assert(orchard_predict_begin(&adapter,&link,100,100000));
        const mlan_callbacks saved=adapter.callbacks;
        if (!n) adapter.callbacks.moal_unaligned_access.moal_read_u32=NULL;
        action_start(p);
        if (n) {
            action_exchange(OrchardActionBaseline,0);
            if (n==1) orchard_mailbox_cancel(&p->box);
            action_exchange(OrchardActionInstall,0);
            if (n>=2) {
                action_exchange(OrchardActionInspect,0);
                assert(filtering->phase==OrchardActionOpen);
                if (n==2) orchard_mailbox_cancel(&p->box);
                if (n==3) orchard_association_changed(&station);
                if (n==4) station.curr_bss_params.bss_descriptor.mac_address[5]^=1;
                if (n==5) ++station.curr_bss_params.bss_descriptor.channel;
                if (n==6) adapter.priv[1]->mgmt_frame_passthru_mask=1;
                if (n==7) now=p->result.requested_ns+100000000;
                assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked);
                if (n==4) station.curr_bss_params.bss_descriptor.mac_address[5]^=1;
                if (n==5) --station.curr_bss_params.bss_descriptor.channel;
                if (n==6) {
                    assert(adapter.priv[1]->mgmt_frame_passthru_mask==1);
                    adapter.priv[1]->mgmt_frame_passthru_mask=0;
                }
                if (n==7) {
                    action_exchange(OrchardActionRemove,0);
                    action_exchange(OrchardActionVerify,0);
                }
            }
        }
        assert(filtering->phase==(n==7 ? OrchardActionReleased : OrchardActionUncertain));
        assert(!filtering->window && p->prediction.target.phase==OrchardPredictRetired);
        assert(!peer_gate_clock(p,0) && !mapped && !timer && !adapter.curr_cmd);
        assert(writes==(n ? 8 : 0));
        action_end(saved,n ? 8 : 0);
        orchard_aw_disconnected(&adapter.orchard_aw);
        adapter.orchard_probe_slot=NULL;
        adapter.orchard_secondary_owner=NULL;
    }
}
