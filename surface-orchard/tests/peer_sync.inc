// SPDX-License-Identifier: GPL-2.0-only
static void controls(const orchard_aw_grant *g,orchard_local_aw local,const t_u8 *schedule)
{
    orchard_aw_state *state=&adapter.orchard_aw;
    const orchard_peer_binding *peer=&g->peer;
    assert(state->latest==5 && !state->control.seen);
    t_u8 bytes[26],*r=bytes+1;
    unsigned orders=0, length_faults=0;
    for (unsigned i=0;i<3125;++i) {
        unsigned used=0, code=i;
        orchard_aw_revoke(state);
        for (unsigned j=0;j<5;++j) {
            unsigned field=code%5;
            code/=5;
            if (used&(1u<<field)) break;
            used|=1u<<field;
            const unsigned n=sync_record(g,field,r);
            assert(orchard_aw_update(&adapter,peer,fields_sync[field],r,n));
            assert(orchard_aw_configured(&state->control,g)==(j==4));
        }
        if (used==31) ++orders;
    }
    assert(orders==120);
    for (unsigned i=0;i<5;++i) {
        unsigned n=sync_record(g,i,r);
        for (unsigned j=0;j<=25;++j) if (j!=n) {
            sync_setup(&adapter,g);
            assert(!orchard_aw_update(&adapter,peer,fields_sync[i],r,j));
            assert(!state->control.seen);
            ++length_faults;
        }
        for (unsigned byte=0;byte<n;++byte) {
            // The first two period octets, master address and mode
            // support multiple values. They have separate tests below.
            if ((i==1 && (byte==16 || byte==17)) ||
                (i==2 && ((byte>=8 && byte<=13) || byte==16))) continue;
            sync_setup(&adapter,g);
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
        sync_setup(&adapter,g);
        assert(orchard_aw_update(&adapter,peer,OrchardSyncParams,r,24));
        assert(state->control.period==110 && orchard_aw_configured(&state->control,g));
        orchard_aw_revoke(state);
    }
    for (unsigned i=0;i<9;++i) {
        sync_setup(&adapter,g);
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
    assert(!orchard_aw_replace(&adapter,g,&local,schedule,400));
    sync_setup(&adapter,g);
    sync_record(g,2,r);
    ++r[13];
    assert(orchard_aw_update(&adapter,peer,OrchardSyncState,r,24));
    ++local.revision;
    assert(!orchard_aw_replace(&adapter,g,&local,schedule,400));
    --r[13];
    assert(orchard_aw_update(&adapter,peer,OrchardSyncState,r,24));
    assert(!orchard_aw_replace(&adapter,g,&local,schedule,400));
    ++local.revision;
    assert(orchard_aw_replace(&adapter,g,&local,schedule,400));
    t_u8 disabled[12]={1};
    assert(orchard_aw_update(&adapter,0,OrchardSyncEnable,disabled,sizeof(disabled)));
    assert(!state->local.revision && !state->control.seen && state->latest==8);
    sync_setup(&adapter,g);
    assert(!orchard_aw_replace(&adapter,g,&local,schedule,400));
    puts("Passed: 120 control orders, 125 incorrect lengths, stale master and disabled synchronization.");
}
