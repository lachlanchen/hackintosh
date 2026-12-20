// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerEgress.h"
#include "PeerClockWorker.h"

/* Timing elements for one prospective PSF/MIF. No frame, Apple pointer,
 * service data, address choice, channel operation or transmission here. */
typedef struct {
    t_u8 bytes[3+33+3+38];
} orchard_announcement;

static inline void orchard_announce_u16(t_u8 *p,t_u16 n)
{
    p[0]=(t_u8)n;
    p[1]=(t_u8)(n>>8);
}

/* The caller has to bound the actual first on-air bit. A host enqueue
 * instant does not do that. Every possible scheduler edge and drift must
 * give the same TU. The unwrapped local ordinal selects the extended AW. */
static inline int orchard_announce_time(const orchard_boundary *b,t_u64 ordinal,t_u32 ppm,
                                         t_u64 first,t_u64 last,t_u16 *countdown)
{
    const t_u64 unit=1024000;
    if (!b || !countdown || !b->generation || b->ordinal>=~(t_u64)0-1 || ordinal!=b->ordinal+1 ||
        !ppm || ppm>1000 || first>last || !b->lower_ns || b->lower_ns>=b->upper_ns ||
        b->upper_ns-b->lower_ns>1000000 || first<b->upper_ns || last-b->lower_ns>=16*unit) return 0;
    const t_u64 margin=(16*unit*ppm+999999)/1000000;
    if (first-b->upper_ns<4*unit+margin || last-b->lower_ns>=12*unit-margin) return 0;
    const unsigned early=(unsigned)((first-b->upper_ns-margin)/unit);
    const unsigned late=(unsigned)((last-b->lower_ns+margin)/unit);
    if (early!=late) return 0;
    *countdown=(t_u16)(64-16*(ordinal%4)-early);
    return 1;
}

static inline int orchard_announce_fields(const orchard_aw_state *s,t_u16 countdown,
                                          orchard_announcement *out)
{
    if (!s || !out || !orchard_aw_configured(&s->control,&s->remote)) return 0;
    const unsigned ch=s->control.channel;
    t_u16 mask=0;
    if (!orchard_local_mask(s->request,sizeof(s->request),ch,&mask) || mask!=0xffff) return 0;
    orchard_announcement data={{0}};
    t_u8 *sync=data.bytes+3,*seq=sync+33+3;
    data.bytes[0]=4; data.bytes[1]=33;
    sync[0]=sync[3]=(t_u8)ch;
    orchard_announce_u16(sync+1,countdown);
    sync[4]=4;
    sync[5]=sync[11]=sync[13]=16;
    orchard_announce_u16(sync+7,s->control.period);
    // Interop profile only. Do not infer a radio mode from these bits.
    orchard_announce_u16(sync+9,0x1800);
    sync[15]=countdown>48 ? (t_u8)(countdown-48) : 0;
    sync[17]=sync[18]=sync[19]=sync[20]=3;
    __builtin_memcpy(sync+21,s->control.master,6);
    sync[27]=4;
    orchard_announce_u16(sync+29,s->local.counter);
    orchard_announce_u16(sync+31,s->local.counter);
    data.bytes[36]=18; data.bytes[37]=38;
    seq[0]=15; seq[1]=seq[3]=3;
    seq[4]=seq[5]=255;
    for (unsigned i=0;i<16;++i) {
        seq[6+i*2]=(t_u8)ch;
        seq[7+i*2]=ch==6 ? 81 : orchard_home_lower(ch) ? 115 : 124;
    }
    orchard_aw_timing t={0};
    if (!orchard_aw_decode(data.bytes,sizeof(data.bytes),ch,&t) ||
        t.home!=mask || t.counter!=s->local.counter || t.remaining!=countdown ||
        t.guard!=4 || !orchard_aw_interior(&t) ||
        __builtin_memcmp(t.master,s->control.master,6)) return 0;
    *out=data;
    return 1;
}

static inline int orchard_announce_published(orchard_probe *p,t_u64 policy,t_u64 revision,t_u64 now,
                                               t_u64 last,t_u64 *serial)
{
    orchard_publication *pub=&p->publication;
    if (!orchard_reply_take(pub)) return 0;
    const int ok=__atomic_load_n(&pub->state,__ATOMIC_ACQUIRE)==OrchardReplyReady &&
        pub->serial && (!*serial || pub->serial==*serial) && pub->policy==policy &&
        pub->revision==revision && p->result.sampled_ns==pub->registration.sampled_ns &&
        orchard_registration_same(&p->result,&pub->registration) &&
        pub->observed_ns>=p->result.sampled_ns && pub->observed_ns<=now && now>=pub->last_ns &&
        last<=pub->until_ns &&
        __atomic_load_n(&pub->state,__ATOMIC_ACQUIRE)==OrchardReplyReady;
    if (ok) {
        *serial=pub->serial;
        pub->last_ns=now;
    }
    orchard_reply_drop(pub);
    return ok;
}

/* MLAN worker only, while holding the same prediction and all four marks.
 * Recheck the live ordinal and publication after the last callback. */
static inline int orchard_announce_current(mlan_adapter *a,orchard_probe *p,t_u64 policy,t_u64 revision,
                                           t_u64 first,t_u64 last,t_u64 *stamp,t_u64 *serial,t_u16 *countdown)
{
    const orchard_aw_state *s=&a->orchard_aw;
    const orchard_phase_io *io=&p->prediction.local;
    const orchard_local_phase *proof=&io->proof;
    const orchard_local_tick *expected=&proof->initial;
    orchard_local_tick tick={0};
    orchard_home_slot slot={0};
    t_u64 before=0,after=0;
    if (!orchard_data_agreement(a,p,policy,revision,&before) || before<*stamp ||
        !orchard_announce_published(p,policy,revision,before,last,serial) ||
        !orchard_phase_bound(a,p) || !io->read_local || io->retired || !proof->boundary.generation ||
        !io->read_local(io->context,&tick) ||
        !orchard_data_agreement(a,p,policy,revision,&after) || after<before || after>first ||
        !orchard_phase_bound(a,p) || io->retired || !io->clocks.consumed || io->clocks.discard ||
        io->clocks.issued!=2 || proof->pair!=&io->clocks || proof->marks!=4 || !proof->inside_main ||
        proof->target!=&p->prediction.target.grant || proof->guard!=4 || proof->stamp>before ||
        proof->latest+1!=revision || tick.policy!=policy || expected->policy!=policy ||
        tick.generation!=expected->generation || tick.ordinal!=expected->ordinal ||
        (t_u16)tick.ordinal!=s->local.counter || __builtin_memcmp(tick.master,s->control.master,6) ||
        __builtin_memcmp(expected->master,tick.master,6) ||
        !orchard_aw_same_peer(&expected->binding,&tick.binding) ||
        !orchard_aw_same_peer(&tick.binding,&s->remote.peer) ||
        !orchard_boundary_current(&proof->boundary,tick.generation,tick.ordinal,policy,
                                  proof->reference.after_ns,s->remote.slot.start_ns) ||
        !orchard_aw_slot(a,revision,&s->remote.peer,&slot) || before<slot.start_ns ||
        last>=slot.end_ns || slot.end_ns-last<slot.worst_ns ||
        !orchard_announce_time(&proof->boundary,tick.ordinal,proof->ppm,first,last,countdown) ||
        !orchard_announce_published(p,policy,revision,after,last,serial)) return 0;
    *stamp=after;
    return 1;
}

static inline int orchard_announce_plan(mlan_adapter *a,orchard_probe *p,t_u64 policy,t_u64 revision,
                                       t_u64 first,t_u64 last,orchard_announcement *out)
{
    orchard_announcement start,end;
    t_u64 stamp=0,serial=0;
    t_u16 left=0,right=0;
    if (!a || !p || !policy || !revision || !out || !first || first>last ||
        !orchard_announce_current(a,p,policy,revision,first,last,&stamp,&serial,&left) ||
        !orchard_announce_fields(&a->orchard_aw,left,&start) ||
        !orchard_announce_current(a,p,policy,revision,first,last,&stamp,&serial,&right) ||
        left!=right || !orchard_announce_fields(&a->orchard_aw,right,&end) ||
        __builtin_memcmp(&start,&end,sizeof(end))) return 0;
    *out=end;
    return 1;
}
