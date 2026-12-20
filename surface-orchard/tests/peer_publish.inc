// SPDX-License-Identifier: GPL-2.0-only
#ifdef ORCHARD_HOST_MAILBOX
#include "PeerPublish.h"
#include "peer_threads.inc"
#include "peer_change.inc"

extern void peer_gate(orchard_probe *,orchard_probe *,t_u64);

static unsigned publish_fault,publish_reads;
static mlan_status publishing_clock(t_void *context,t_u64 *stamp)
{
    assert(context==&adapter);
    *stamp=now;
    if (++publish_reads==publish_fault/4+1) switch (publish_fault%4) {
    case 0: orchard_aw_withdraw(&adapter.orchard_aw); break;
    case 1: orchard_aw_revoke(&adapter.orchard_aw); break;
    case 2: --*stamp; break;
    case 3: adapter.scan_processing=MTRUE; break;
    }
    return MLAN_STATUS_SUCCESS;
}

static void check_publication(const orchard_aw_grant *g,const orchard_local_aw *local)
{
    static orchard_probe first,second;
    static orchard_secondary startup;
    const orchard_aw_state saved=adapter.orchard_aw;
    const t_u8 processing=adapter.mlan_processing;
    void *old=adapter.orchard_probe_slot,*start=adapter.orchard_secondary_owner;
    __builtin_memset(&first,0,sizeof(first));
    __builtin_memset(&second,0,sizeof(second));
    __builtin_memset(&startup,0,sizeof(startup));
    startup.owner=&adapter;
    startup.host=adapter.pmoal_handle;
    startup.issued=startup.completed=3;
    startup.finished=startup.notified=startup.verified=1;
    startup.association=g->peer.association-1;
    __builtin_memcpy(startup.epoch,g->peer.epoch,sizeof(startup.epoch));
    __builtin_memcpy(startup.original[0],station.curr_addr,6);
    __builtin_memcpy(startup.local,g->peer.local,6);
    adapter.orchard_secondary_owner=&startup;
    adapter.orchard_probe_slot=&second;
    adapter.mlan_processing=MTRUE;
    for (unsigned i=0;i<2;++i) {
        orchard_probe *p=i ? &second : &first;
        p->startup=&startup;
#ifdef ORCHARD_PEER_STATION
        assert(orchard_worker_pin(p,MNULL));
#endif
        p->observation=ORCHARD_MATCHED;
        p->box.owner=&p->reads;
        p->reads.owner=&adapter;
        p->retired=1;
        orchard_peer_registration *r=&p->result;
        r->probe=p->token=71+i*3;
        r->association=p->link=g->peer.association;
        r->requested_ns=now-10000+i*5000;
        r->sampled_ns=r->requested_ns+1000;
        r->adapter=(uintptr_t)&adapter;
        r->channel=g->peer.channel;
        __builtin_memcpy(r->bssid,g->slot.bssid,6);
        __builtin_memcpy(r->local[0],station.curr_addr,6);
        __builtin_memcpy(r->local[1],g->peer.local,6);
        __builtin_memcpy(r->epoch,startup.epoch,sizeof(r->epoch));
        __builtin_memcpy(p->generation,r->epoch,sizeof(r->epoch));
        assert(orchard_registration_valid(r));
    }
    second.original=&first;
    second.bound_ns=now-7000;
    orchard_publication *box=&second.publication;
    orchard_peer_registration *r=&second.result;
    const t_u64 end=local->close_ns-g->slot.worst_ns;
    orchard_sync_request out,expected;
    uint64_t token=0;
    assert(!orchard_reply(box,r,OrchardSyncEnable,now,&token,&out));
    orchard_worker_publish(&adapter);
    assert(box->state==OrchardReplyReady && box->until_ns==end && box->serial==1);
    peer_gate(&first,&second,now);
    threaded_replies(box,r,g,local);
    for (unsigned i=0;i<6;++i) {
        const enum orchard_sync_key key=fields_sync[i];
        token=0;
        assert(orchard_reply(box,r,key,now,&token,&out) && token);
        assert(orchard_aw_answer(&adapter,&g->peer,local->policy,local->revision,key,&expected));
        assert(!__builtin_memcmp(&expected,&out,sizeof(out)));
        assert(!orchard_reply(box,r,fields_sync[(i+1)%6],now,&token,0));
        assert(orchard_reply(box,r,key,now,&token,0));
        orchard_worker_publish(&adapter);
        assert(!orchard_reply(box,r,key,now,&token,0));
    }
    for (unsigned i=0;i<11;++i) {
        orchard_peer_registration bad=*r;
        switch (i) {
        case 0: ++bad.adapter; break;
        case 1: ++bad.association; break;
        case 2: bad.epoch[0]+=2; break;
        case 3: bad.epoch[1]+=2; break;
        case 4: ++bad.probe; break;
        case 5: ++bad.requested_ns; break;
        case 6: --bad.sampled_ns; break;
        case 7: ++bad.channel; break;
        case 8: bad.local[0][4]^=1; break;
        case 9: bad.local[1][4]^=1; break;
        case 10: bad.bssid[4]^=1; break;
        }
        token=0;
        assert(!orchard_reply(box,&bad,OrchardSyncEnable,now,&token,&out) && !token);
    }
    token=0;
    assert(!orchard_reply(box,r,OrchardSyncComplete,now,&token,&out));
    assert(orchard_reply(box,r,OrchardSyncEnable,end,&token,&out));
    assert(!orchard_reply(box,r,OrchardSyncEnable,end+1,&token,0));
    assert(!orchard_reply(box,r,OrchardSyncEnable,end,&token,0));
    assert(!orchard_aw_publish(&adapter,box,r)); // earlier than last successful gate read
    box->last_ns=now;
    orchard_worker_publish(&adapter);
    assert(box->state==OrchardReplyReady && orchard_reply_take(box));
    token=0;
    assert(!orchard_reply(box,r,OrchardSyncEnable,now,&token,&out));
    orchard_worker_publish(&adapter);
    assert(!token && box->state==OrchardReplyEmpty);
    orchard_reply_drop(box);
    for (publish_fault=0;publish_fault<52;++publish_fault) {
        adapter.orchard_aw=saved;
        adapter.orchard_aw.publication_state=&box->state;
        box->last_ns=now;
        adapter.callbacks.moal_get_boot_ktime=publishing_clock;
        adapter.scan_processing=MFALSE;
        publish_reads=0;
        orchard_worker_publish(&adapter);
        // Withdrawing just the publication does not invalidate the
        // current record's independent pair of home-clock samples.
        const unsigned at=publish_fault/4+1;
        const unsigned reads=at+(!(publish_fault%4) && (at&1) && at<13);
        if (publish_reads!=reads || box->state!=OrchardReplyEmpty || box->busy)
            fprintf(stderr,"Publication interruption %u: reads %u, state %u, busy %u\n",
                    publish_fault,publish_reads,box->state,box->busy);
        assert(box->state==OrchardReplyEmpty && !box->busy);
        assert(publish_reads==reads);
        assert(!orchard_reply(box,r,OrchardSyncEnable,now,&token,&out) && !token);
    }
    adapter.scan_processing=MFALSE;
    adapter.callbacks.moal_get_boot_ktime=continuous;
    adapter.orchard_aw=saved;
    orchard_worker_publish(&adapter);
    assert(orchard_reply(box,r,OrchardSyncEnable,now,&token,&out));
    orchard_aw_retire_slot(&adapter.orchard_aw);
    assert(!orchard_reply(box,r,OrchardSyncEnable,now,&token,0));
    adapter.orchard_aw=saved;
    orchard_worker_publish(&adapter);
    assert(box->state==OrchardReplyReady);
    first.box.cancelled=1;
    orchard_worker_publish(&adapter);
    assert(box->state==OrchardReplyEmpty);
    first.box.cancelled=0;
    box->serial=UINT64_MAX>>6;
    orchard_worker_publish(&adapter);
    assert(box->state==OrchardReplyEmpty && box->serial==(UINT64_MAX>>6));
    adapter.orchard_aw=saved;
    box->serial=0;
    change_orders(&second,g,*local,saved.request);
    change_refusals(&second,g,saved.request);
    change_interrupt(&second,g);
    change_host(&second,g,saved.request);
    change_threads_test(&second,g);
    adapter.orchard_aw=saved;
    adapter.mlan_processing=processing;
    adapter.orchard_probe_slot=old;
    adapter.orchard_secondary_owner=start;
    puts("Peer publication: six reads, 11 mismatched registrations, 52 interrupted builds, expiry and contention.");
}
#endif
