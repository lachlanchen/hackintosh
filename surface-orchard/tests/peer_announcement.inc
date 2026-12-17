// SPDX-License-Identifier: GPL-2.0-only
#include "PeerAnnouncement.h"

static unsigned announcement_ok;

static void announcement_bounds(void)
{
    const t_u64 edge=1000000000,unit=1024000;
    orchard_boundary b={.generation=1,.ordinal=65535,.lower_ns=edge-200000,.upper_ns=edge+200000};
    t_u16 result=0;
    for (unsigned i=0;i<65536;++i) {
        b.ordinal=65535+i;
        for (unsigned pos=4;pos<12;++pos) {
            t_u64 first=edge+pos*unit;
            result=0;
            assert(!orchard_announce_time(&b,b.ordinal+1,1000,first,first+1,&result) && !result);
            assert(orchard_announce_time(&b,b.ordinal+1,1000,first+225000,first+790000,&result));
            assert(result==64-16*(i%4)-pos);
            assert(!orchard_announce_time(&b,b.ordinal+1,1000,first+225000,first+825000,&result));
        }
    }
    b.ordinal=0;
    const t_u64 t=edge+6*unit+500000;
    assert(!orchard_announce_time(&b,1,1,t,t-1,&result));
    assert(!orchard_announce_time(&b,1,1001,t,t,&result));
    assert(!orchard_announce_time(&b,1,0,t,t,&result));
    assert(!orchard_announce_time(&b,65537,1,t,t,&result));
    assert(!orchard_announce_time(&b,1,1,1,t,&result));
    assert(!orchard_announce_time(&b,1,1,t,~(t_u64)0,&result));
    b.ordinal=~(t_u64)0;
    assert(!orchard_announce_time(&b,0,1,t,t,&result));
    puts("Discovery timing: 65536 ordinals, 524288 accepted TU ranges, 1048576 ambiguous or late ranges refused.");
}

static struct {
    orchard_probe *probe;
    unsigned fault,reads;
} announcement_change;

static int announcement_read(void *context,orchard_local_tick *tick)
{
    orchard_probe *p=announcement_change.probe;
    if (!read_ordinal(context,tick)) return 0;
    if (++announcement_change.reads!=2) return 1;
    switch (announcement_change.fault) {
    case 0: ++p->publication.serial; break;
    case 1: orchard_withdraw(&p->publication); break;
    case 2: ++p->publication.registration.association; break;
    case 3: ++p->publication.revision; break;
    case 4: p->publication.last_ns=now+1; break;
    case 5: ++tick->generation; break;
    case 6: adapter.scan_processing=MTRUE; break;
    case 7: p->prediction.local.retired=1; break;
    case 8: ++adapter.orchard_aw.control.period; break;
    case 9: return 0;
    }
    return 1;
}

static void announcement_channels(const orchard_aw_state *s,t_u16 countdown)
{
    orchard_aw_state test=*s;
    orchard_announcement out;
    const t_u8 channel[]={6,44,149},op[]={81,115,124};
    for (unsigned i=0;i<3;++i) {
        test.control.binding.channel=test.remote.peer.channel=test.control.channel=channel[i];
        for (unsigned j=0;j<16;++j) {
            test.request[j*12+16]=channel[i];
            test.request[j*12+20]=i ? 0x12 : 0xa;
        }
        assert(orchard_announce_fields(&test,countdown,&out));
        for (unsigned j=0;j<16;++j) {
            assert(out.bytes[45+2*j]==channel[i] && out.bytes[46+2*j]==op[i]);
            test.request[j*12+16]=i ? 6 : 44;
            test.request[j*12+20]=i ? 0xa : 0x12;
            assert(!orchard_announce_fields(&test,countdown,&out));
            test.request[j*12+16]=channel[i];
            test.request[j*12+20]=i ? 0x12 : 0xa;
        }
    }
}

static void announcement_worker(orchard_probe *p,orchard_home_slot usable)
{
    orchard_aw_state *s=&adapter.orchard_aw;
    orchard_phase_io *io=&p->prediction.local;
    const t_u64 policy=s->policy,rev=s->local.revision;
    assert(!adapter.mlan_processing && !locked && aligned_at && io->read_local);
    adapter.mlan_processing=MTRUE;
    t_u64 start=now;
    const t_u64 end=usable.end_ns-usable.worst_ns;
    orchard_announcement record={{0}};
    t_u16 countdown=0;
    for (;start+1000<=end;start+=10000)
        if (orchard_announce_time(&io->proof.boundary,io->proof.initial.ordinal,io->proof.ppm,
                                  start,start+1000,&countdown)) break;
    assert(start+1000<=end && countdown && now>=usable.start_ns);
    assert(orchard_announce_plan(&adapter,p,policy,rev,start,start+1000,&record));
    int (*reader)(void *,orchard_local_tick *)=io->read_local;
    void *context=io->context;
    if (binding_clock) {
        assert(reader && reader!=read_ordinal && context!=&active_tick);
        peer_handoff_clock_checks();
        puts("Controller clock: synchronized local rollover through two anchors, calibration and four marks.");
        // Fault injection below requires a writer for the otherwise private counter.
        io->read_local=read_ordinal;
        io->context=&active_tick;
    }
    const t_u8 *d=record.bytes;
    assert(sizeof(record)==77 && d[0]==4 && d[1]==33 && !d[2] && d[3]==44 && d[6]==44 &&
           orchard_aw16(d+4)==countdown && orchard_aw16(d+10)==s->control.period &&
           orchard_aw16(d+12)==0x1800 && d[18]==countdown-48 &&
           !__builtin_memcmp(d+24,s->control.master,6) && orchard_aw16(d+32)==4 &&
           orchard_aw16(d+34)==4 && d[36]==18 && d[37]==38 && !d[38]);
    for (unsigned i=0;i<16;++i) assert(d[45+2*i]==44 && d[46+2*i]==115);
    const orchard_aw_state stable=*s;
    const orchard_local_tick original=active_tick;
    const orchard_local_phase phase=io->proof;
    announcement_channels(s,countdown);
    for (unsigned f=0;f<18;++f) {
        const unsigned state=p->publication.state;
        const t_u64 serial=p->publication.serial;
        t_u64 first=start,last=start+1000;
        switch (f) {
        case 0: io->retired=1; break;
        case 1: io->proof.guard=3; break;
        case 2: io->proof.boundary.lower_ns=0; break;
        case 3: ++active_tick.generation; break;
        case 4: active_tick.ordinal+=65536; break;
        case 5: ++active_tick.binding.association; break;
        case 6: active_tick.master[5]^=1; break;
        case 7: s->request[16+12*15]=48; break;
        case 8: s->control.period=0; break;
        case 9: ++s->local.counter; break;
        case 10: ++s->local.revision; break;
        case 11: ++s->policy; break;
        case 12: ++s->remote.master[5]; break;
        case 13: first=now-1; break;
        case 14: last=end+1; break;
        case 15: orchard_withdraw(&p->publication); break;
        case 16: p->publication.busy=1; break;
        case 17: p->publication.serial=0; break;
        }
        orchard_announcement out=record;
        out.bytes[0]=255;
        assert(!orchard_announce_plan(&adapter,p,policy,rev,first,last,&out));
        assert(out.bytes[0]==255 && !__builtin_memcmp(out.bytes+1,record.bytes+1,sizeof(record)-1));
        *s=stable;
        active_tick=original;
        io->proof=phase;
        io->retired=0;
        p->publication.state=state;
        p->publication.busy=0;
        p->publication.serial=serial;
    }
    const orchard_publication saved=p->publication;
    announcement_change.probe=p;
    io->read_local=announcement_read;
    for (unsigned i=0;i<10;++i) {
        announcement_change.fault=i;
        announcement_change.reads=0;
        orchard_announcement out={{0}};
        assert(!orchard_announce_plan(&adapter,p,policy,rev,start,start+1000,&out));
        assert(!out.bytes[0] && announcement_change.reads==2 && !p->publication.busy);
        io->retired=0;
        adapter.scan_processing=MFALSE;
        p->publication=saved;
        *s=stable;
    }
    io->read_local=reader;
    io->context=context;
    announcement_change.probe=NULL;
    adapter.mlan_processing=MFALSE;
    assert(!orchard_announce_plan(&adapter,p,policy,rev,start,start+1000,&record));
    ++announcement_ok;
}
