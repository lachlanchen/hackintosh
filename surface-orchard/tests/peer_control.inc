// SPDX-License-Identifier: GPL-2.0-only
// Synthetic settings only, not signals from the Apple peer stack.
static const enum orchard_sync_key fields_sync[]={
    OrchardSyncEnable, OrchardSyncParams, OrchardSyncState,
    OrchardSyncPresence, OrchardSyncChannel, OrchardSyncSequence
};

static unsigned sync_record(const orchard_aw_grant *g,unsigned field,t_u8 *r)
{
    __builtin_memset(r,0,24);
    r[0]=1;
    switch (fields_sync[field]) {
    case OrchardSyncEnable: r[8]=1; return 12;
    case OrchardSyncParams: r[4]=r[8]=r[12]=16; r[16]=110; return 24;
    case OrchardSyncState:
        r[4]=1; r[16]=2; __builtin_memcpy(r+8,g->master,6); return 24;
    case OrchardSyncPresence: r[4]=4; return 8;
    case OrchardSyncChannel: r[4]=g->peer.channel; return 8;
    default: assert(0); return 0;
    }
}

static t_u64 sync_setup(mlan_adapter *a,const orchard_aw_grant *g,const t_u8 *schedule)
{
    t_u8 buf[25],*r=buf+1;
    for (unsigned i=0;i<5;++i) {
        unsigned n=sync_record(g,i,r);
        assert(orchard_aw_update(a,&g->peer,fields_sync[i],r,n));
        __builtin_memset(r,0x99,n);
    }
    assert(orchard_aw_update(a,&g->peer,OrchardSyncSequence,schedule,OrchardSequenceBytes));
    assert(orchard_aw_configured(&a->orchard_aw.control,g));
    const t_u64 policy=orchard_aw_policy(a,&g->peer);
    assert(policy);
    return policy;
}
