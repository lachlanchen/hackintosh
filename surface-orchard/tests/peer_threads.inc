// SPDX-License-Identifier: GPL-2.0-only
#include <pthread.h>

/* Only the test rendezvous waits. Neither queue's production code may
 * spin or sleep if the other side is changing a record. */
enum { PublicationRounds=600, ConcurrentRounds=16384 };
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t wake;
    unsigned turn;
    orchard_publication *box;
    orchard_peer_registration registration;
    orchard_sync_request expected[6];
    uint64_t sample;
} publication_test;

static void await_turn(publication_test *t,unsigned turn)
{
    assert(!pthread_mutex_lock(&t->lock));
    while (t->turn<turn) assert(!pthread_cond_wait(&t->wake,&t->lock));
    assert(t->turn==turn);
    assert(!pthread_mutex_unlock(&t->lock));
}

static void signal_turn(publication_test *t,unsigned turn)
{
    assert(!pthread_mutex_lock(&t->lock));
    assert(t->turn+1==turn);
    t->turn=turn;
    assert(!pthread_cond_signal(&t->wake));
    assert(!pthread_mutex_unlock(&t->lock));
}

static void *reply_gate(void *arg)
{
    publication_test *t=arg;
    for (unsigned i=0;i<PublicationRounds;++i) {
        const enum orchard_sync_key key=fields_sync[i%6];
        orchard_sync_request answer;
        uint64_t serial=0;
        await_turn(t,4*i+1);
        assert(orchard_reply(t->box,&t->registration,key,t->sample,&serial,&answer));
        assert(!__builtin_memcmp(&answer,&t->expected[i%6],sizeof(answer)));
        signal_turn(t,4*i+2);
        await_turn(t,4*i+3);
        assert(orchard_reply(t->box,&t->registration,key,t->sample,&serial,NULL)==((i+i/6)%3==0));
        signal_turn(t,4*i+4);
    }
    // No ordering within this loop. A successful copy must always be a
    // complete, single version, even if it is withdrawn before confirmation.
    await_turn(t,4*PublicationRounds+1);
    for (unsigned i=0;i<ConcurrentRounds;++i) {
        const enum orchard_sync_key key=fields_sync[i%6];
        orchard_sync_request answer;
        uint64_t serial=0;
        if (!orchard_reply(t->box,&t->registration,key,t->sample,&serial,&answer)) continue;
        orchard_sync_request expected=t->expected[i%6];
        if (key==OrchardSyncParams) expected.bytes[16]=(serial>>6)&1 ? 100 : 110;
        assert(!__builtin_memcmp(&expected,&answer,sizeof(answer)));
        orchard_reply(t->box,&t->registration,key,t->sample,&serial,NULL);
    }
    return NULL;
}

static void threaded_replies(orchard_publication *box,const orchard_peer_registration *r,
                             const orchard_aw_grant *g,const orchard_local_aw *local)
{
    publication_test t={.box=box,.registration=*r,.sample=now};
    for (unsigned i=0;i<6;++i)
        assert(orchard_aw_answer(&adapter,&g->peer,local->policy,local->revision,fields_sync[i],&t.expected[i]));
    assert(!pthread_mutex_init(&t.lock,NULL) && !pthread_cond_init(&t.wake,NULL));
    pthread_t gate;
    assert(!pthread_create(&gate,NULL,reply_gate,&t));
    for (unsigned i=0;i<PublicationRounds;++i) {
        orchard_worker_publish(&adapter);
        signal_turn(&t,4*i+1);
        await_turn(&t,4*i+2);
        if ((i+i/6)%3==1) orchard_aw_withdraw(&adapter.orchard_aw);
        if ((i+i/6)%3==2) orchard_worker_publish(&adapter);
        signal_turn(&t,4*i+3);
        await_turn(&t,4*i+4);
    }
    const t_u16 saved=adapter.orchard_aw.control.period;
    orchard_aw_withdraw(&adapter.orchard_aw);
    signal_turn(&t,4*PublicationRounds+1);
    for (unsigned i=0;i<ConcurrentRounds;++i) {
        // Worker-only data. A busy reader prevents a new serial.
        adapter.orchard_aw.control.period=(box->serial+1)&1 ? 100 : 110;
        orchard_worker_publish(&adapter);
    }
    assert(!pthread_join(gate,NULL));
    orchard_aw_withdraw(&adapter.orchard_aw);
    adapter.orchard_aw.control.period=saved;
    orchard_worker_publish(&adapter);
    assert(!pthread_cond_destroy(&t.wake) && !pthread_mutex_destroy(&t.lock));
    puts("Peer gate: 200 confirmed, 200 revoked, 200 replaced and 16384 concurrent attempts per queue.");
}
