// SPDX-License-Identifier: GPL-2.0-only
extern int peer_getter(const orchard_sync_request *,enum orchard_sync_key,
                       enum orchard_sync_key,void *,unsigned,void *,unsigned);

static unsigned answer_fault, answer_reads;
static mlan_status answer_clock(t_void *context,t_u64 *stamp)
{
    assert(context==&adapter);
    *stamp=now;
    if (++answer_reads!=1+answer_fault/6) return MLAN_STATUS_SUCCESS;
    switch (answer_fault%6) {
    case 0: adapter.radio_on=MFALSE; break;
    case 1: station.media_connected=MFALSE; break;
    case 2: adapter.scan_processing=MTRUE; break;
    case 3: ++adapter.orchard_aw.latest; break;
    case 4: ++adapter.orchard_aw.policy; break;
    case 5: adapter.country_code[0]='Z'; break;
    }
    return MLAN_STATUS_SUCCESS;
}

static void check_answers(const orchard_aw_grant *grant,const orchard_local_aw *local,
                          const t_u8 *schedule)
{
    const t_u64 original_time=now;
    const orchard_aw_state saved=adapter.orchard_aw;
    const orchard_peer_binding *peer=&grant->peer;
    t_u8 expected[400],guard[402],*dst=guard+1;
    unsigned refused=0,stale=0;
    for (unsigned i=0;i<6;++i) {
        const enum orchard_sync_key key=fields_sync[i];
        orchard_sync_request record;
        __builtin_memset(&record,0xaa,sizeof(record));
        assert(orchard_aw_answer(&adapter,peer,local->policy,local->revision,key,&record));
        __builtin_memset(expected,0,sizeof(expected));
        const unsigned n=sync_input(grant,i,expected,schedule);
        if (key==OrchardSyncSequence)
            __builtin_memset(expected+OrchardActiveSequenceBytes,0,400-OrchardActiveSequenceBytes);
        assert(record.count==n && record.key==key && !__builtin_memcmp(record.bytes,expected,400));
        __builtin_memset(guard,0x55,sizeof(guard));
        assert(peer_getter(&record,key,key,dst,n,dst,0));
        assert(!__builtin_memcmp(dst,expected,n) && guard[0]==0x55);
        for (unsigned k=n;k<=400;++k) assert(dst[k]==0x55);
        __builtin_memset(guard,0x55,sizeof(guard));
        for (unsigned j=0;j<412;++j) {
            if (j==n) continue;
            const enum orchard_sync_key field=j==402 ? fields_sync[(i+1)%6] : key;
            void *arg=j==403 ? dst+1 : j==404 ? NULL : dst;
            assert(!peer_getter(&record,key,field,dst,j<402 ? j : n,arg,j>404 ? j-404 : 0));
            for (unsigned k=0;k<sizeof(guard);++k) assert(guard[k]==0x55);
            ++refused;
        }
        for (unsigned f=0;f<25;++f) {
            orchard_peer_binding link=*peer;
            t_u64 sequence=local->revision,policy=local->policy;
            switch (f) {
            case 0: ++sequence; break;
            case 1: ++policy; break;
            case 2: ++link.association; break;
            case 3: ++link.epoch[0]; break;
            case 4: ++link.epoch[1]; break;
            case 5: ++link.remote[1]; break;
            case 6: now=local->open_ns-1; break;
            case 7: now=local->close_ns; break;
            case 8: adapter.radio_on=MFALSE; break;
            case 9: station.media_connected=MFALSE; break;
            case 10: orchard_aw_revoke(&adapter.orchard_aw); break;
            case 11: ++adapter.orchard_aw.control.master[1]; break;
            case 12: adapter.scan_processing=MTRUE; break;
            default:
                answer_reads=0;
                answer_fault=f-13;
                adapter.callbacks.moal_get_boot_ktime=answer_clock;
                break;
            }
            __builtin_memset(&record,0xaa,sizeof(record));
            assert(!orchard_aw_answer(&adapter,&link,policy,sequence,key,&record));
            assert(!record.count && !record.key);
            for (unsigned j=0;j<400;++j) assert(!record.bytes[j]);
            adapter.orchard_aw=saved;
            now=original_time;
            adapter.radio_on=MTRUE;
            station.media_connected=MTRUE;
            adapter.scan_processing=MFALSE;
            adapter.country_code[0]=local->country[0];
            adapter.callbacks.moal_get_boot_ktime=continuous;
            ++stale;
        }
    }
    assert(refused==2466 && stale==150);
    puts("Peer readback: 6 timing replies, 2466 invalid or stale outputs, 150 stale agreements.");
}
