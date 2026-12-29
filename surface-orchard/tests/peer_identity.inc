// SPDX-License-Identifier: GPL-2.0-only
// Exercise the real MLAN IOCTL and PCIe command path with a simulated card.
enum identity_fault {
    Matching, Changed, OtherPort, BadTag, WrongAction, BadToken, Aborted, Reconnected,
    Expired, LostPower, LateScan, Malformed, FailedCommand, RetiredPeer, NumIdentityFaults
};

static void identity_response(unsigned slot,enum identity_fault fault)
{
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
}

static void identity_reply(unsigned slot,enum identity_fault fault)
{
    assert(!mapped && !locked && !timer && !adapter.curr_cmd);
    writes=0;
    if (dispatch) {
        adapter.data_sent=MTRUE;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    } else assert(wlan_exec_next_cmd(&adapter)==MLAN_STATUS_SUCCESS);
    identity_response(slot,fault);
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

#ifdef ORCHARD_HOST_MAILBOX
#include "PeerRegistrationWorker.h"
extern void peer_create_cases(const orchard_peer_registration *);
static void history_result(orchard_probe *p,int matched)
{
    orchard_peer_registration registration;
    assert(!orchard_registration_snapshot(&adapter,p,33,&registration));
    assert(!registration.adapter && !registration.probe);
    assert(orchard_host_probe_history(NULL,&adapter,33)==ORCHARD_UNOBSERVED);
    assert(orchard_host_probe_history(p,NULL,33)==ORCHARD_REJECTED);
    assert(orchard_host_probe_history(p,&station,33)==ORCHARD_REJECTED);
    assert(orchard_host_probe_history(p,&adapter,0)==ORCHARD_REJECTED);
    assert(orchard_host_probe_history(p,&adapter,34)==ORCHARD_REJECTED);
    assert(orchard_host_probe_history(p,&adapter,33)==(matched ? ORCHARD_MATCHED : ORCHARD_REJECTED));
    if (!matched) return;
    assert(!adapter.mlan_processing && !orchard_worker_confirm(p,&adapter,now));
    adapter.mlan_processing=MTRUE;
    assert(orchard_worker_confirm(p,&adapter,now));
    assert(!orchard_registration_snapshot(&adapter,p,34,&registration));
    assert(orchard_registration_snapshot(&adapter,p,33,&registration));
    assert(orchard_registration_valid(&registration));
    assert(registration.sampled_ns==now && registration.probe==33);
    peer_create_cases(&registration);
    assert(!orchard_worker_confirm(p,&adapter,now+1));
    now=p->requested_ns+99999999;
    assert(orchard_worker_confirm(p,&adapter,now));
    ++now;
    assert(!orchard_worker_confirm(p,&adapter,now-1));
    assert(!orchard_registration_snapshot(&adapter,p,33,&registration));
    assert(!registration.adapter && !registration.probe);
    adapter.mlan_processing=MFALSE;
    orchard_host_probe_abort(p);
    assert(orchard_host_probe_history(p,&adapter,33)==ORCHARD_REJECTED);
}

#ifdef ORCHARD_PEER_STATION
static void station_refusals(void)
{
    static orchard_probe slot;
    for (unsigned fault=0;fault<7;fault++) {
        startup_for_join(fault&1);
        __builtin_memset(&slot,0,sizeof(slot));
        assert(orchard_host_probe_bind(&slot));
        t_u8 pin[6]={2,7,6,5,4,3};
        switch (fault) {
        case 0: __builtin_memset(pin,0,6); break;
        case 1: pin[0]=3; break;
        case 2: pin[0]=4; break;
        case 3: __builtin_memcpy(pin,startup.local,6); break;
        case 4: orchard_association_changed(&station); break;
        case 5: orchard_secondary_cancel(&startup); break;
        case 6: break; /* valid pin, but live firmware cache still on old address */
        }
        assert(!orchard_host_probe_after_set(&slot,&adapter,71,MNULL));
        assert(orchard_host_probe_after_set(&slot,&adapter,71,pin)==(fault==6));
        if (fault==6) {
            adapter.data_sent=MTRUE; /* command-only fixture, no station TX queue */
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
            adapter.data_sent=MFALSE;
            assert(slot.retired && slot.observation==ORCHARD_REJECTED);
        } else assert(!adapter.orchard_probe_slot);
        assert(!slot.reads.issued && !writes && !mapped && !timer && !locked);
        adapter.orchard_probe_slot=MNULL;
        adapter.orchard_secondary_owner=MNULL;
    }
    puts("Peer station: 7 invalid or stale station pins refused before the first GET.");
}
#endif

#ifdef ORCHARD_DEFER_HOME
#include "peer_first_home.inc"
#endif

static void renewal_returns(int deferred)
{
    (void)deferred;
    static orchard_probe first,renewal,extra;
    static mlan_adapter wrong;
    unsigned issued=0,late=0,ok=0;
    for (unsigned stage=0;stage<3;++stage) for (unsigned fault=0;fault<9;++fault) {
        startup_for_join((stage+fault)&1);
        __builtin_memset(&first,0,sizeof(first));
        __builtin_memset(&renewal,0,sizeof(renewal));
        __builtin_memset(&extra,0,sizeof(extra));
        assert(orchard_host_probe_bind(&first) && orchard_host_probe_bind(&renewal) &&
               orchard_host_probe_bind(&extra));
#ifdef ORCHARD_DEFER_HOME
        if (deferred) outside_and_back(&first,home_ok);
#endif
#ifdef ORCHARD_PEER_STATION
        t_u8 saved[6];
        __builtin_memcpy(saved,station.curr_addr,6);
        if (stage<2) {
            t_u8 evidence[6]={2,7,6,5,4,3};
            if (stage==1) __builtin_memcpy(evidence,saved,6); /* original restored */
            __builtin_memcpy(station.curr_addr,evidence,6);
            assert(orchard_host_probe_after_set(&first,&adapter,71,evidence));
            __builtin_memset(evidence,0,6);
        } else
#endif
        assert(orchard_host_probe_arm(&first,&adapter,71));
        assert(!orchard_host_probe_renew(&renewal,&first,&adapter,71,now));
        adapter.data_sent=MTRUE;
        readback=&first.reads;
        probe=&first;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        for (unsigned i=0;i<3;++i) {
            identity_response(i&1,Matching);
            mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
            ++issued;
        }
        orchard_peer_registration original={0},fresh={0};
        assert(orchard_host_probe_read(&first,&adapter,71,now,&original));
        assert(!__builtin_memcmp(original.local[0],station.curr_addr,6));
        assert(!orchard_host_probe_read(&first,&adapter,71,now-1,&fresh));
        assert(!orchard_host_probe_read(&first,&adapter,71,now,&first.result));
        now+=500000000; /* The BSD port arrived after the original observation expired. */
        assert(!orchard_host_probe_read(&first,&adapter,71,now,&fresh));
        const t_u64 bound=now;
        assert(!orchard_host_probe_renew(&renewal,&first,&adapter,72,bound));
        assert(!orchard_host_probe_renew(&renewal,&first,&adapter,71,original.sampled_ns-1));
        assert(!orchard_host_probe_renew(&first,&first,&adapter,71,bound));
        assert(!orchard_host_probe_renew(&renewal,&first,&wrong,71,bound));
        assert(!renewal.armed && adapter.orchard_probe_slot==&first);
        assert(orchard_host_probe_renew(&renewal,&first,&adapter,71,bound));
#ifdef ORCHARD_PEER_STATION
        assert(!__builtin_memcmp(renewal.station,station.curr_addr,6));
#endif
        assert(renewal.token==74 && renewal.original==&first && adapter.orchard_probe_slot==&renewal);
        assert(!orchard_host_probe_renew(&extra,&first,&adapter,71,bound));
        writes=0;
        readback=&renewal.reads;
        probe=&renewal;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        for (unsigned i=0;i<3;++i) {
            assert(readback->issued==i+1 && readback->completed==i && !probe->observation);
            assert(!orchard_host_probe_read(probe,&adapter,74,now,&fresh));
            assert(orchard_mailbox_complete(&first.box,&adapter,&first.reads.req[i],
                                           MLAN_STATUS_SUCCESS)==ORCHARD_STALE);
            assert(orchard_mailbox_complete(&renewal.box,&adapter,&first.reads.req[i],
                                           MLAN_STATUS_SUCCESS)==ORCHARD_FOREIGN);
            ++late;
            const unsigned faultAt=i==stage ? fault : 0;
            enum identity_fault faultCode=Matching;
            switch (faultAt) {
            case 1: orchard_host_probe_abort(&first); break;
            case 2: orchard_host_probe_abort(&renewal); break;
            case 3: faultCode=Reconnected; break;
            case 4: faultCode=Expired; break;
            case 5: faultCode=BadToken; break;
            case 6: faultCode=Changed; break;
            case 7: faultCode=OtherPort; break;
            case 8: orchard_secondary_cancel(&startup); break;
            }
            identity_response(i&1,faultCode);
            mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
            ++issued;
            if (faultAt) break;
        }
        assert(probe->retired && !probe->box.active && !mapped && !locked && !timer);
        assert(!node.pioctl_buf && !node.respbuf && orchard_clock_idle(&adapter));
        assert(!orchard_host_probe_read(probe,&adapter,71,now,&fresh));
        assert(!orchard_host_probe_read(probe,&station,74,now,&fresh));
        assert(orchard_host_probe_read(probe,&adapter,74,now,&fresh)==!fault);
        if (!fault) {
            ++ok;
            assert(orchard_registration_renewed(&original,&fresh,bound));
            assert(!orchard_registration_renewed(&original,&fresh,bound+1));
            assert(!orchard_registration_same(&original,&fresh));
            assert(!orchard_host_probe_renew(&extra,probe,&adapter,74,now));
            assert(orchard_host_probe_read(probe,&adapter,74,bound+99999999,&fresh));
            assert(!orchard_host_probe_read(probe,&adapter,74,bound+100000000,&fresh));
            orchard_host_probe_abort(&first);
            assert(!orchard_host_probe_read(probe,&adapter,74,now,&fresh));
        }
#ifdef ORCHARD_PEER_STATION
        __builtin_memcpy(station.curr_addr,saved,6);
#endif
        adapter.data_sent=MFALSE;
        adapter.orchard_probe_slot=MNULL;
        adapter.orchard_secondary_owner=MNULL;
    }
    probe=NULL;
    readback=NULL;
    assert(ok==3 && issued==138 && late==57);
    puts("Peer revalidation: 138 reads, 57 stale replies, 3 fresh triples, 24 interrupted.");
}

#ifdef ORCHARD_PEER_DEMAND
static void demand_refusals(void)
{
    static orchard_probe slot;
    enum { cancelled, newLink, slowWorker, republished, scanning, changedStation, changedPeer,
           lostSlot, differentHost, backdated, future, wrongToken, cleared, faults };
    for (unsigned fault=0;fault<faults;++fault) {
        startup_for_join(fault&1);
        __builtin_memset(&slot,0,sizeof(slot));
        assert(orchard_host_probe_bind(&slot));
        slot.family_ns=~(t_u64)0;
        assert(orchard_host_probe_arm(&slot,&adapter,99) && slot.held_token==99);
        adapter.data_sent=MTRUE;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        assert(!slot.reads.issued && !slot.requested_ns && !slot.retired && !writes);
        now+=88000000000ULL;
        slot.family_ns=now;
        switch (fault) {
        case cancelled: slot.family_ns=~(t_u64)0; orchard_host_probe_abort(&slot); break;
        case newLink: orchard_association_changed(&station); break;
        case slowWorker:
            card.cmdrsp_buf=MNULL;
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
            assert(!slot.reads.issued && !slot.retired && !writes);
            now+=100000000;
            card.cmdrsp_buf=&rx;
            break;
        case republished: orchard_retire(adapter.priv[1]); assert(orchard_publish(adapter.priv[1])); break;
        case scanning: adapter.scan_processing=MTRUE; break;
        case changedStation: station.curr_addr[4]^=4; break;
        case changedPeer: adapter.priv[1]->curr_addr[4]^=4; break;
        case lostSlot: orchard_secondary_cancel(&startup); break;
        case differentHost: adapter.orchard_secondary_owner=MNULL; break;
        case backdated: slot.family_ns=slot.held_ns-1; break;
        case future: slot.family_ns=now+100000000; break;
        case wrongToken: ++slot.held_token; break;
        case cleared: slot.family_ns=0; break;
        }
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        if (fault==changedStation) station.curr_addr[4]^=4;
        if (fault==changedPeer) adapter.priv[1]->curr_addr[4]^=4;
        adapter.scan_processing=MFALSE;
        assert(slot.retired && slot.observation==ORCHARD_REJECTED && !slot.reads.issued);
        assert(!writes && !mapped && !timer && !locked && orchard_clock_idle(&adapter));
        adapter.data_sent=MFALSE;
        adapter.orchard_probe_slot=MNULL;
        adapter.orchard_secondary_owner=MNULL;
    }
    printf("On demand: %u stale requests refused before GET, including late worker.\n",faults);
}
#endif

/* One kick, then interrupts only. The fixture supplies replies, never a
 * second submit, so the worker must notice completion and buffer release. */
static void worker_returns(void)
{
    static orchard_probe slot;
    unsigned matches=0,rejected=0,commands=0;
    __builtin_memset(&slot,0,sizeof(slot));
    assert(orchard_host_probe_bind(&slot) && !orchard_host_probe_arm(&slot,&adapter,99));
#ifdef ORCHARD_PEER_DEMAND
    demand_refusals();
#endif
    for (unsigned fault=0;fault<12;++fault) {
        startup_for_join(fault&1);
        __builtin_memset(&slot,0,sizeof(slot));
        assert(orchard_host_probe_bind(&slot));
        if (fault>=9) {
            if (fault==9) orchard_association_changed(&station);
            if (fault==10) orchard_secondary_cancel(&startup);
            if (fault==11) { orchard_retire(adapter.priv[1]); assert(orchard_publish(adapter.priv[1])); }
            assert(!orchard_host_probe_arm(&slot,&adapter,99));
            assert(!adapter.orchard_probe_slot && !writes);
            adapter.orchard_secondary_owner=MNULL;
            continue;
        }
        assert(orchard_host_probe_arm(&slot,&adapter,99));
        writes=0;
        adapter.data_sent=MTRUE;
        /* Another operation still owns the response buffer. A pending
         * probe may not block the main worker waiting for it. */
        card.cmdrsp_buf=NULL;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        assert(!slot.reads.issued && !slot.retired && !writes);
        card.cmdrsp_buf=&rx;
        switch (fault) {
        case 0: orchard_host_probe_abort(&slot); break;
        case 1: orchard_association_changed(&station); break;
        case 2: now+=100000000; break;
        case 3: orchard_retire(adapter.priv[1]); assert(orchard_publish(adapter.priv[1])); break;
        case 4: adapter.scan_processing=MTRUE; break;
        case 5: station.curr_addr[4]^=4; break;
        case 6: adapter.priv[1]->curr_addr[4]^=4; break;
        case 7: orchard_secondary_cancel(&startup); break;
        case 8: adapter.orchard_secondary_owner=MNULL; break;
        }
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        if (fault==5) station.curr_addr[4]^=4;
        if (fault==6) adapter.priv[1]->curr_addr[4]^=4;
        adapter.scan_processing=MFALSE;
        assert(slot.retired && slot.observation==ORCHARD_REJECTED && !slot.reads.issued);
        assert(!writes && !mapped && !timer && !locked && orchard_clock_idle(&adapter));
        adapter.data_sent=MFALSE;
        adapter.orchard_probe_slot=MNULL;
        adapter.orchard_secondary_owner=MNULL;
    }
    for (unsigned stage=0;stage<3;++stage) {
        for (unsigned fault=0;fault<NumIdentityFaults+1;++fault) {
            assert(orchard_clock_idle(&adapter) && !adapter.orchard_probe_slot);
            startup_for_join((stage+fault)&1);
            __builtin_memset(&slot,0,sizeof(slot));
            probe=&slot;
            readback=&slot.reads;
            writes=0;
            assert(!orchard_host_probe_arm(probe,&adapter,33));
            assert(orchard_host_probe_bind(probe));
            assert(!orchard_host_probe_arm(probe,&adapter,0));
            assert(orchard_host_probe_arm(probe,&adapter,33));
            assert(!orchard_host_probe_arm(probe,&adapter,34));
            adapter.data_sent=MTRUE;
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
            for (unsigned i=0;i<3;++i) {
                unsigned issue=stage==i ? fault : 0;
                assert(!adapter.mlan_processing && !probe->observation);
                assert(orchard_host_probe_history(probe,&adapter,33)==ORCHARD_UNOBSERVED);
                assert(readback->issued==i+1 && readback->completed==i);
                if (issue==NumIdentityFaults) orchard_host_probe_abort(probe);
                identity_response(i&1,issue==NumIdentityFaults ? Matching : (enum identity_fault)issue);
                mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
                assert(!adapter.mlan_processing && !adapter.cmd_resp_received && !locked);
                assert(readback->completed==i+1);
                ++commands;
                if (issue) break;
            }
            if (fault==RetiredPeer) assert(orchard_publish(adapter.priv[1]));
            adapter.radio_on=MTRUE;
            adapter.scan_processing=MFALSE;
            assert(probe->retired && !probe->box.active && writes==8 && !timer && !mapped);
            assert(!node.pioctl_buf && !node.respbuf && orchard_clock_idle(&adapter));
            assert(probe->observation==(fault ? ORCHARD_REJECTED : ORCHARD_MATCHED));
            history_result(probe,!fault);
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && writes==8);
            if (fault) ++rejected; else ++matches;
            adapter.data_sent=MFALSE;
            adapter.orchard_probe_slot=MNULL; // Simulate teardown only after drain.
            adapter.orchard_secondary_owner=MNULL;
        }
    }
    probe=NULL;
    readback=NULL;
    assert(matches==3 && rejected==42 && commands==93);
    puts("MLAN main worker: 13 pre-submit refusals, 93 reads, 3 matching triples, 42 faulted drains.");
    puts("History: 45 drained observations, wrong host/link rejected, 3 expiry and withdrawal checks.");
}
#endif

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
#ifdef ORCHARD_HOST_MAILBOX
    worker_returns();
#ifdef ORCHARD_PEER_STATION
    station_refusals();
#endif
    renewal_returns(0);
#ifdef ORCHARD_DEFER_HOME
    first_home_refusals();
#ifdef ORCHARD_PEER_LATE
    desktop_reconnect();
#ifdef ORCHARD_PEER_JOIN
    desktop_receipt();
#endif
#endif
    renewal_returns(1);
    reset_home_fixture();
#endif
#endif
    readback=NULL;
    orchard_retire(&peer);
    adapter.priv[1]=NULL;
    adapter.priv_num=1;
    puts("Passed: 174 read-only MAC commands, 6 matching triples and 78 refused attempts; station preserved.");
}
