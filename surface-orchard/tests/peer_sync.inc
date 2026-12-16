// SPDX-License-Identifier: GPL-2.0-only
extern int peer_setter(orchard_sync_request *, enum orchard_sync_key,
                       enum orchard_sync_key, const void *, unsigned, void *);

static unsigned sync_input(const orchard_aw_grant *g,unsigned i,t_u8 *p,const t_u8 *schedule)
{
    if (i<5) return sync_record(g,i,p);
    __builtin_memcpy(p,schedule,OrchardActiveSequenceBytes);
    __builtin_memset(p+OrchardActiveSequenceBytes,0xaa,OrchardSequenceBytes-OrchardActiveSequenceBytes);
    return OrchardSequenceBytes;
}

static void typed_controls(const orchard_aw_grant *g,const t_u8 *schedule)
{
    orchard_aw_state *state=&adapter.orchard_aw;
    const orchard_peer_binding *peer=&g->peer;
    t_u8 bytes[402],*p=bytes+1;
    orchard_sync_request copy;
    unsigned denied=0;
    orchard_aw_revoke(state);
    for (unsigned i=0;i<6;++i) {
        const unsigned n=sync_input(g,i,p,schedule);
        const enum orchard_sync_key key=fields_sync[i];
        assert(peer_setter(&copy,key,key,p,n,p));
        const unsigned active=key==OrchardSyncSequence ? 204u : n;
        assert(copy.key==key && copy.count==n && !__builtin_memcmp(copy.bytes,p,active));
        __builtin_memset(p,0xcc,n);
        for (unsigned j=active;j<sizeof(copy.bytes);++j) assert(!copy.bytes[j]);
        assert(orchard_aw_update(&adapter,peer,copy.key,copy.bytes,copy.count));
        assert(orchard_aw_configured(&state->control,g)==(i==5));
        assert(!!orchard_aw_policy(&adapter,peer)==(i==5));
    }
    __builtin_memset(&copy,0xcc,sizeof(copy));
    assert(!__builtin_memcmp(state->request,schedule,OrchardActiveSequenceBytes));
    for (unsigned k=OrchardActiveSequenceBytes;k<400;++k) assert(!state->request[k]);
    for (unsigned i=0;i<6;++i) {
        unsigned n=sync_input(g,i,p,schedule);
        enum orchard_sync_key key=fields_sync[i];
        const unsigned lengths=i<5 ? 26 : 402;
        for (unsigned j=0;j<lengths+3;++j) {
            if (j==n) continue;
            sync_setup(&adapter,g,schedule);
            state->local.revision=state->latest;
            enum orchard_sync_key envelope=j==lengths ? fields_sync[(i+1)%6] : key;
            void *arg=j==lengths+1 ? p+1 : j==lengths+2 ? NULL : p;
            assert(!peer_setter(&copy,key,envelope,p,j<lengths ? j : n,arg));
            assert(copy.key==key && !copy.count);
            for (unsigned k=0;k<sizeof(copy.bytes);++k) assert(!copy.bytes[k]);
            assert(!orchard_aw_update(&adapter,peer,copy.key,copy.bytes,copy.count));
            assert(!state->control.seen && !state->local.revision);
            for (unsigned k=0;k<400;++k) assert(!state->request[k]);
            ++denied;
        }
        for (unsigned j=0;j<3;++j) {
            orchard_peer_binding stale=*peer;
            if (j<2) ++stale.epoch[j]; else ++stale.association;
            sync_setup(&adapter,g,schedule);
            assert(peer_setter(&copy,key,key,p,n,p));
            assert(!orchard_aw_update(&adapter,&stale,copy.key,copy.bytes,copy.count));
            assert(!state->control.seen && !state->local.revision);
        }
    }
    assert(denied==544);
    puts("Passed: six typed setters, 544 mismatched envelopes, 18 stale owner updates.");
}

static void controls(const orchard_aw_grant *g,orchard_local_aw local,const t_u8 *schedule)
{
    orchard_aw_state *state=&adapter.orchard_aw;
    const orchard_peer_binding *peer=&g->peer;
    assert(state->latest==5 && !state->control.seen);
    typed_controls(g,schedule);
    t_u8 bytes[402],*r=bytes+1;
    unsigned orders=0, length_faults=0;
    for (unsigned i=0;i<46656;++i) {
        unsigned used=0, code=i;
        orchard_aw_revoke(state);
        for (unsigned j=0;j<6;++j) {
            unsigned field=code%6;
            code/=6;
            if (used&(1u<<field)) break;
            used|=1u<<field;
            const unsigned n=sync_input(g,field,r,schedule);
            assert(orchard_aw_update(&adapter,peer,fields_sync[field],r,n));
            assert(orchard_aw_configured(&state->control,g)==(j==5));
            assert(!!orchard_aw_policy(&adapter,peer)==(j==5));
        }
        if (used==63) ++orders;
    }
    assert(orders==720);
    for (unsigned i=0;i<5;++i) {
        unsigned n=sync_record(g,i,r);
        for (unsigned j=0;j<=25;++j) if (j!=n) {
            sync_setup(&adapter,g,schedule);
            assert(!orchard_aw_update(&adapter,peer,fields_sync[i],r,j));
            assert(!state->control.seen);
            ++length_faults;
        }
        for (unsigned byte=0;byte<n;++byte) {
            // The first two period octets, master address and mode
            // support multiple values. They have separate tests below.
            if ((i==1 && (byte==16 || byte==17)) ||
                (i==2 && ((byte>=8 && byte<=13) || byte==16))) continue;
            sync_setup(&adapter,g,schedule);
            r[byte]^=0x80;
            assert(!orchard_aw_update(&adapter,peer,fields_sync[i],r,n));
            assert(!state->control.seen);
            r[byte]^=0x80;
        }
    }
    assert(length_faults==125);
    for (unsigned i=0;i<4;++i) {
        sync_record(g,1,r);
        __builtin_memset(r+4+4*i,255,4);
        assert(!orchard_aw_update(&adapter,peer,OrchardSyncParams,r,24));
        sync_setup(&adapter,g,schedule);
        assert(orchard_aw_update(&adapter,peer,OrchardSyncParams,r,24));
        assert(state->control.period==110 && orchard_aw_configured(&state->control,g));
        orchard_aw_revoke(state);
    }
    for (unsigned i=0;i<9;++i) {
        sync_setup(&adapter,g,schedule);
        sync_record(g,2,r);
        switch (i) {
        case 0: r[8]|=1; break;
        case 1: __builtin_memset(r+8,0,6); break;
        case 2: __builtin_memcpy(r+8,peer->local,6); break;
        case 3: r[16]=0; break;
        case 4: r[20]=0x20; break;
        case 5: r[4]=2; break;
        case 6: r[4]=3; break;
        case 7: adapter.radio_on=MFALSE; break;
        case 8: ++state->control.binding.association; break;
        }
        assert(!orchard_aw_update(&adapter,peer,OrchardSyncState,r,24));
        adapter.radio_on=MTRUE;
        assert(!state->control.seen);
    }
    local.revision=6;
    assert(!orchard_aw_replace(&adapter,g,&local));
    sync_setup(&adapter,g,schedule);
    sync_record(g,2,r);
    ++r[13];
    assert(orchard_aw_update(&adapter,peer,OrchardSyncState,r,24));
    ++local.revision;
    local.policy=orchard_aw_policy(&adapter,peer);
    assert(!orchard_aw_replace(&adapter,g,&local));
    --r[13];
    assert(orchard_aw_update(&adapter,peer,OrchardSyncState,r,24));
    local.policy=orchard_aw_policy(&adapter,peer);
    assert(!orchard_aw_replace(&adapter,g,&local));
    ++local.revision;
    assert(orchard_aw_replace(&adapter,g,&local));
    t_u8 disabled[12]={1};
    assert(orchard_aw_update(&adapter,0,OrchardSyncEnable,disabled,sizeof(disabled)));
    assert(!state->local.revision && !state->control.seen && state->latest==8);
    local.policy=sync_setup(&adapter,g,schedule);
    assert(!orchard_aw_replace(&adapter,g,&local));
    puts("Passed: 720 control orders, 125 incorrect scalar lengths, stale master and disabled synchronization.");
}
