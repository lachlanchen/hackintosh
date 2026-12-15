// SPDX-License-Identifier: GPL-2.0-only
#include "PeerApply.h"

static orchard_sync_request changing_request(const orchard_aw_grant *g,unsigned i,
                                              const t_u8 *schedule)
{
    orchard_sync_request input={0};
    input.key=fields_sync[i];
    if (i<5) input.count=sync_record(g,i,input.bytes);
    else {
        input.count=OrchardSequenceBytes;
        __builtin_memcpy(input.bytes,schedule,OrchardActiveSequenceBytes);
        __builtin_memset(input.bytes+OrchardActiveSequenceBytes,0x77,
                         OrchardSequenceBytes-OrchardActiveSequenceBytes);
    }
    return input;
}

static void change_orders(orchard_probe *p,const orchard_aw_grant *g,orchard_local_aw local,
                          const t_u8 *schedule)
{
    orchard_change *c=&p->change;
    orchard_aw_state *s=&adapter.orchard_aw;
    orchard_publication *pub=&p->publication;
    uint64_t last=0;
    for (unsigned order=0;order<720;++order) {
        unsigned indices[6]={0,1,2,3,4,5},code=order;
        assert(orchard_worker_target(&adapter,g));
        assert(!s->control.seen && !s->local.revision && orchard_aw_settled(s));
        for (unsigned left=6;left;--left) {
            const unsigned index=code%left;
            code/=left;
            orchard_sync_request r=changing_request(g,indices[index],schedule);
            indices[index]=indices[left-1];
            uint64_t ticket=0;
            t_u64 old=s->policy;
            assert(orchard_change_offer(c,pub,&p->result,&r,now,&ticket));
            assert(ticket==++last && !orchard_aw_settled(s));
            assert(orchard_change_status(c,&p->result,now,ticket)==OrchardChangePending);
            assert(orchard_change_status(c,&p->result,c->until_ns+1,ticket)==OrchardChangeInvalid);
            assert(!orchard_aw_policy(&adapter,&g->peer));
            if (r.key==OrchardSyncSequence) {
                for (unsigned i=OrchardActiveSequenceBytes;i<OrchardSequenceBytes;++i)
                    assert(!c->request.bytes[i]);
                r.bytes[399]^=1;
            }
            assert(orchard_worker_apply(&adapter));
            assert(s->policy==old+1 && !orchard_aw_settled(s));
            assert(!orchard_aw_policy(&adapter,&g->peer));
            local.revision=s->latest+1;
            local.policy=s->policy;
            assert(!orchard_aw_replace(&adapter,g,&local));
            assert(orchard_worker_apply(&adapter) && s->policy==old+1);
            assert(orchard_change_status(c,&p->result,now,ticket-1)==OrchardChangeInvalid);
            assert(orchard_change_status(c,&p->result,now,ticket)==OrchardChangeCanConfirm);
            assert(orchard_change_confirm(c,pub,&p->result,&r,now,ticket));
            assert(orchard_change_status(c,&p->result,now,ticket)==OrchardChangeInvalid);
            assert(!c->request.count && orchard_aw_settled(s));
            assert(!!orchard_aw_policy(&adapter,&g->peer)==(left==1));
        }
        local.revision=s->latest+1;
        assert(orchard_aw_replace(&adapter,g,&local));
        orchard_worker_publish(&adapter);
        assert(pub->state==OrchardReplyReady);
    }
    assert(last==720*6 && c->ticket==last);
}

static orchard_probe *changing;
static unsigned change_fault,change_reads;
static mlan_status changing_time(t_void *context,t_u64 *stamp)
{
    assert(context==&adapter);
    *stamp=now;
    if (++change_reads==change_fault/13+1) switch (change_fault%13) {
    case 0: orchard_change_cancel(&changing->change,&changing->publication); break;
    case 1: ++adapter.orchard_epoch[0]; break;
    case 2: ++adapter.orchard_epoch[1]; break;
    case 3: ++adapter.orchard_association; break;
    case 4: changing->box.cancelled=1; break;
    case 5: adapter.country_code[0]='A'; break;
    case 6: adapter.scan_processing=MTRUE; break;
    case 7: changing->result.adapter^=8; break;
    case 8: *stamp=changing->change.until_ns+1; break;
    case 9: --*stamp; break;
    case 10: orchard_association_changed(&station); break;
    case 11: orchard_retire(adapter.priv[1]); break;
    case 12: return MLAN_STATUS_FAILURE;
    }
    return MLAN_STATUS_SUCCESS;
}

static void change_interrupt(orchard_probe *p,const orchard_aw_grant *g)
{
    orchard_change *c=&p->change;
    orchard_sync_request input=changing_request(g,0,NULL);
    orchard_publication *pub=&p->publication;
    t_u64 association=adapter.orchard_association,epochs[2];
    orchard_stamp(&adapter,epochs);
    const uintptr_t owner=p->result.adapter;
    const t_u8 region=adapter.country_code[0];
    changing=p;
    for (change_fault=0;change_fault<26;++change_fault) {
        assert(orchard_worker_target(&adapter,g));
        uint64_t ticket=0;
        assert(orchard_change_offer(c,pub,&p->result,&input,now,&ticket));
        adapter.callbacks.moal_get_boot_ktime=changing_time;
        change_reads=0;
        const int applied=orchard_worker_apply(&adapter);
        if (applied || change_reads!=change_fault/13+1)
            fprintf(stderr,"Peer change fault %u: %u reads, applied=%d\n",change_fault,change_reads,applied);
        assert(!applied && change_reads==change_fault/13+1);
        assert(!adapter.orchard_aw.control.seen && !adapter.orchard_aw.local.revision);
        assert(!c->phase && !c->busy && !c->request.count && !pub->state);
        adapter.callbacks.moal_get_boot_ktime=continuous;
        adapter.orchard_epoch[0]=epochs[0];
        adapter.orchard_epoch[1]=epochs[1];
        adapter.orchard_association=association;
        adapter.scan_processing=MFALSE;
        adapter.country_code[0]=region;
        p->box.cancelled=0;
        p->result.adapter=owner;
        assert(!orchard_change_confirm(c,pub,&p->result,&input,now,ticket));
        assert(!orchard_worker_apply(&adapter) && !c->phase);
    }
    changing=NULL;
}

static void change_refusals(orchard_probe *p,const orchard_aw_grant *g,const t_u8 *schedule)
{
    orchard_change *c=&p->change;
    orchard_publication *pub=&p->publication;
    orchard_aw_state *s=&adapter.orchard_aw;
    orchard_sync_request enabled=changing_request(g,0,NULL);
    uint64_t ticket=0;
    orchard_home_slot observed;
    assert(pub->state==OrchardReplyReady && orchard_aw_slot(&adapter,s->latest,&g->peer,&observed));
    assert(orchard_change_offer(c,pub,&p->result,&enabled,now,&ticket));
    assert(!pub->state && !orchard_aw_slot(&adapter,s->latest,&g->peer,&observed));
    assert(!orchard_change_confirm(c,pub,&p->result,&enabled,now,ticket));
    assert(!orchard_worker_apply(&adapter) && !s->control.seen && !s->local.revision);
    for (unsigned fault=0;fault<20;++fault) {
        assert(orchard_worker_target(&adapter,g));
        orchard_sync_request r=changing_request(g,fault==2?2:5,schedule);
        orchard_peer_registration reg=p->result;
        ticket=0;
        if (fault==0) --r.count;
        if (fault==1) ++r.bytes[5];
        if (fault==2) r.bytes[13]^=1;
        if (fault==3) ++reg.sampled_ns;
        if (fault==4) ticket=1;
        int held=fault==5;
        if (held) assert(orchard_change_take(c));
        int queued=orchard_change_offer(c,pub,&reg,&r,now,&ticket);
        assert(queued==(fault==1 || fault==2 || fault>=6));
        if (held) orchard_change_drop(c);
        if (queued && fault<=2) assert(!orchard_worker_apply(&adapter));
        if (fault>=6) {
            assert(orchard_worker_apply(&adapter));
            t_u64 time=now;
            switch (fault) {
            case 6: ++ticket; break;
            case 7: --ticket; break;
            case 8: ticket=0; break;
            case 9: --r.count; break;
            case 10: r.key=OrchardSyncState; break;
            case 11: r.bytes[OrchardActiveSequenceBytes-1]^=1; break;
            case 12: ++reg.channel; break;
            case 13: ++reg.epoch[1]; break;
            case 14: ++reg.association; break;
            case 15: time=c->until_ns+1; break;
            case 16: --time; break;
            case 17: orchard_change_cancel(c,pub); break;
            case 18: assert(orchard_change_take(c)); break;
            case 19: assert(orchard_change_confirm(c,pub,&reg,&r,now,ticket)); break;
            }
            assert(!orchard_change_confirm(c,pub,&reg,&r,time,ticket));
            if (fault==18) orchard_change_drop(c);
        }
        assert(!orchard_worker_apply(&adapter) && !c->phase && !c->busy && !c->request.count);
        assert(!s->control.seen && !s->local.revision && !pub->state);
    }
    assert(orchard_worker_target(&adapter,g));
    ticket=0;
    assert(orchard_change_offer(c,pub,&p->result,&enabled,now,&ticket));
    assert(orchard_worker_apply(&adapter));
    const t_u64 before=c->last_ns;
    assert(orchard_change_confirm(c,pub,&p->result,&enabled,c->until_ns,ticket));
    c->last_ns=before;
    c->ticket=~(t_u64)0;
    ticket=0;
    assert(!orchard_change_offer(c,pub,&p->result,&enabled,now,&ticket) && !ticket);
    assert(!orchard_worker_apply(&adapter) && !orchard_worker_target(&adapter,g));
    assert(!orchard_worker_apply(&adapter) && !s->control.seen);
    __builtin_memset(c,0,sizeof(*c));
    puts("Peer change refusals: 20 invalid handoffs, stale agreement blocked, last ns, ticket exhaustion.");
}

extern int peer_gate_change(orchard_probe *,t_u64,const orchard_sync_request *,uint64_t *,int,unsigned);

static void change_host(orchard_probe *p,const orchard_aw_grant *g,const t_u8 *schedule)
{
    orchard_change *c=&p->change;
    uint64_t ticket=0;
    for (unsigned when=0;when<2;++when) for (unsigned cause=1;cause<=13-when;++cause) {
        assert(orchard_worker_target(&adapter,g));
        orchard_sync_request input=changing_request(g,4,NULL);
        ticket=0;
        if (when) {
            assert(peer_gate_change(p,now,&input,&ticket,1,0));
            assert(orchard_worker_apply(&adapter));
        }
        assert(!peer_gate_change(p,now,&input,&ticket,!when,cause));
        assert(c->phase==OrchardChangeCancelled && !orchard_aw_settled(&adapter.orchard_aw));
        assert(!orchard_worker_apply(&adapter) && !c->phase);
        assert(!adapter.orchard_aw.control.seen && !adapter.orchard_aw.local.revision);
    }
    assert(orchard_worker_target(&adapter,g));
    for (unsigned i=0;i<7;++i) {
        orchard_sync_request r=changing_request(g,i==6?0:i,schedule);
        if (i==6) r.bytes[8]=0;
        ticket=0;
        assert(peer_gate_change(p,now,&r,&ticket,1,0));
        const t_u8 busy=adapter.data_sent;
        const int before=writes;
        adapter.mlan_processing=MFALSE;
        adapter.data_sent=MTRUE;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        assert(!adapter.mlan_processing && !locked && writes==before && c->phase==OrchardChangeApplied);
        adapter.data_sent=busy;
        adapter.mlan_processing=MTRUE;
        assert(peer_gate_change(p,now,&r,&ticket,0,0));
        assert(c->phase==OrchardChangeIdle && !!orchard_aw_policy(&adapter,&g->peer)==(i==5));
    }
    assert(!adapter.orchard_aw.control.seen && !adapter.orchard_aw.local.revision);
    puts("C++ peer change: six controls and disable via MLAN main, 25 interrupted gates. No active device.");
}

enum { ChangeQueueRounds=256, ProgressQueries=64 };
typedef struct {
    publication_test steps;
    orchard_probe *p;
    orchard_sync_request r;
} change_threads;

static void *checking_gate(void *arg)
{
    change_threads *job=arg;
    publication_test *steps=&job->steps;
    orchard_probe *p=job->p;
    for (unsigned i=0;i<ChangeQueueRounds;++i) {
        uint64_t ticket=0;
        await_turn(steps,i*4+1);
        job->r.bytes[16]=(i&1) ? 77 : 88;
        assert(orchard_change_offer(&p->change,&p->publication,&p->result,&job->r,steps->sample,&ticket));
        signal_turn(steps,i*4+2);
        for (unsigned n=0;n<ProgressQueries;++n) {
            const enum orchard_change_progress status=orchard_change_status(&p->change,&p->result,steps->sample,ticket);
            assert(status==OrchardChangePending || status==OrchardChangeCanConfirm);
        }
        await_turn(steps,i*4+3);
        assert(orchard_change_status(&p->change,&p->result,steps->sample,ticket)==OrchardChangeCanConfirm);
        assert(orchard_change_confirm(&p->change,&p->publication,&p->result,&job->r,steps->sample,ticket));
        signal_turn(steps,i*4+4);
    }
    return NULL;
}

static void change_threads_test(orchard_probe *p,const orchard_aw_grant *g)
{
    change_threads job={0};
    job.p=p;
    job.r=changing_request(g,1,NULL);
    publication_test *steps=&job.steps;
    steps->sample=now;
    assert(orchard_worker_target(&adapter,g));
    const t_u64 policy=adapter.orchard_aw.policy;
    assert(!pthread_mutex_init(&steps->lock,NULL) && !pthread_cond_init(&steps->wake,NULL));
    pthread_t gate;
    assert(!pthread_create(&gate,NULL,checking_gate,&job));
    for (unsigned i=0;i<ChangeQueueRounds;++i) {
        signal_turn(steps,i*4+1);
        await_turn(steps,i*4+2);
        assert(orchard_worker_apply(&adapter));
        signal_turn(steps,i*4+3);
        await_turn(steps,i*4+4);
        assert(adapter.orchard_aw.policy==policy+i+1 && orchard_aw_settled(&adapter.orchard_aw));
        assert(adapter.orchard_aw.control.period==((i&1) ? 77 : 88));
    }
    assert(!pthread_join(gate,NULL));
    assert(!pthread_cond_destroy(&steps->wake) && !pthread_mutex_destroy(&steps->lock));
    puts("Peer changes: 4320 ordered controls, 26 interrupted clock reads, 256 threaded applications and 16384 queries.");
}
