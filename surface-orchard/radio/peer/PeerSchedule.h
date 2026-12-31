// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerIPv6.h"
#include "PeerCalibration.h"
#include "PeerEvidence.h"

/* Offline same-channel experiment. The caller, not this parser, must
 * authorize a peer and establish the origin and station-TSF uncertainty
 * of its timing data. No discovery or packet submission is done here.
 * Narrow subset: 16 TU windows, presence 4, 16 operating-class entries. */
static inline t_u16 orchard_aw16(const t_u8 *p)
{
    return (t_u16)(p[0] | ((unsigned)p[1] << 8));
}

/* A class-128 AWDL entry may name the primary of a wider 5 GHz group.
 * Require independent evidence of a legacy OFDM action on this primary.
 * Raw NXP RxPD codes 5..12 are not the normalized rate indices 4..11.
 * Never match a group centre, a neighbouring primary or a 6 GHz class. */
static inline t_u16 orchard_aw_channels(const t_u8 *sequence, t_u8 home, t_u8 primary_rate)
{
    t_u16 mask = 0;
    for (unsigned i=0;i<16;++i) {
        const unsigned ch=sequence[2*i], op=sequence[2*i+1];
        if (ch!=home) continue;
        if ((orchard_home_lower(ch) || ch==149) && op==128) {
            if (primary_rate<5 || primary_rate>12) return 0;
            mask|=(t_u16)(1u<<i);
        } else if ((ch==6 && op==81) || (orchard_home_lower(ch) && op==115) ||
                   (ch==149 && (op==124 || op==125)))
            mask |= (t_u16)(1u<<i);
    }
    return mask;
}

#ifdef ORCHARD_PEER_EMBEDDED
#if !defined(ORCHARD_PEER_REPEAT) || !defined(ORCHARD_RX_EVIDENCE)
#error "Embedded peer schedules require the direct receiver and pending selection guard"
#endif

/* A simple sequence has no operating classes. Retain an explicit zero in
 * each class slot, and never extrapolate an unqualified channel change. */
static inline int orchard_aw_simple_home(const orchard_aw_timing *t,t_u8 home)
{
    if (!orchard_home_primary(home) || t->primary_rate<5 || t->primary_rate>12 ||
        t->guard || t->home!=0xffff) return 0;
    for (unsigned i=0;i<16;++i)
        if (t->sequence[i*2]!=home || t->sequence[i*2+1]) return 0;
    return 1;
}

/* This compact variant counts to the next AW, not the end of the EAW.
 * Both sender ticks must agree with BOTH countdowns and the next AW.
 * Only translate the wire ordinal and integer TU count. Never use the
 * sender's clock as a local arrival, latch, phase or time authority. */
static __attribute__((noinline)) int orchard_aw_compact(const t_u8 *ticks,
        const t_u8 *sync,const t_u8 *seq,orchard_aw_timing *t)
{
    if (!ticks || __builtin_memcmp(ticks,ticks+4,4) || sync[4] ||
        orchard_aw16(sync+9)!=0x1800 || orchard_aw16(sync+31)) return 0;
    const t_u32 stamp=orchard_aw16(ticks)|((t_u32)orchard_aw16(ticks+2)<<16);
    const unsigned remaining=(16384u-(stamp&0x3fff))>>10;
    const t_u16 current=(t_u16)(stamp>>14);
    if (!remaining || t->remaining!=remaining || orchard_aw16(sync+15)!=remaining ||
        t->counter!=(t_u16)(current+1u)) return 0;
    t->counter=current;
    t->remaining=(t_u16)(remaining+16u*(3u-(current&3)));
    t->form=OrchardAwSimple;
    for (unsigned i=0;i<16;++i) t->sequence[2*i]=seq[6+i];
    t->home=0xffff;
    return 1;
}
#endif

static inline int orchard_aw_consistent(const orchard_aw_timing *t, t_u8 home)
{
    static const t_u8 zero[6] = {0};
#ifdef ORCHARD_PEER_EMBEDDED
    if (t->form>OrchardAwSimple || (t->form && t->root_claim!=1)) return 0;
#endif
    return !(t->master[0]&1) && __builtin_memcmp(t->master,zero,6) &&
        t->guard<=4 && t->remaining && t->remaining<=64 &&
        ((64u-t->remaining)/16)==(t->counter&3) &&
#ifdef ORCHARD_PEER_EMBEDDED
        (t->form==OrchardAwSimple ? orchard_aw_simple_home(t,home) :
            (t->home && t->home==orchard_aw_channels(t->sequence,home,t->primary_rate)));
#else
        t->home && t->home==orchard_aw_channels(t->sequence,home,t->primary_rate);
#endif
}

/* Only a direct election-v2 root is eligible for our narrow event
 * representation. Do not guess the root from the sender, the AP or
 * the synchronization TLV alone. This is a claim, never peer authority. */
static inline int orchard_aw_root_claim(const t_u8 master[6],const t_u8 *election,
                                        const t_u8 *legacy,const t_u8 *tree)
{
    static const t_u8 zero[8]={0};
    return election && !__builtin_memcmp(election,master,6) &&
        !__builtin_memcmp(election+6,master,6) && !__builtin_memcmp(election+16,zero,4) &&
        !__builtin_memcmp(election+12,election+36,4) &&
        !__builtin_memcmp(election+20,election+24,4) && __builtin_memcmp(election+20,zero,4) &&
        !__builtin_memcmp(election+28,zero,8) &&
        (!legacy || (!legacy[3] && !__builtin_memcmp(legacy+5,master,6) &&
                     !__builtin_memcmp(legacy+11,election+20,8))) &&
        (!tree || !__builtin_memcmp(tree,master,6));
}

static inline int orchard_aw_direct_source(const orchard_aw_timing *t,const orchard_peer_binding *link)
{
    return t && link && t->root_claim==1 && orchard_aw_consistent(t,link->channel) &&
        !__builtin_memcmp(t->master,link->remote,6) && __builtin_memcmp(t->master,link->local,6);
}

static inline int orchard_aw_decode_rate(const t_u8 *data, unsigned bytes, t_u8 home,
                                        t_u8 primary_rate,
#ifdef ORCHARD_PEER_EMBEDDED
                                        const t_u8 *ticks,
#endif
                                        orchard_aw_timing *out)
{
    if (!data || !out || bytes > 2048 || !orchard_home_primary(home))
        return 0;
    const t_u8 *sync = MNULL, *seq = MNULL;
    const t_u8 *election=MNULL,*legacy=MNULL,*tree=MNULL;
    int ambiguous=0;
    unsigned sync_n = 0;
    while (bytes) {
        if (bytes < 3) return 0;
        const unsigned tag = data[0], count = orchard_aw16(data+1);
        if (count > bytes-3) return 0;
        data += 3;
        if (tag == 4) {
#ifdef ORCHARD_PEER_EMBEDDED
            if (sync || (count!=33 && count!=73 && (!ticks || (count!=71 &&
                    (count!=55 || data!=ticks+11))))) return 0;
#else
            if (sync || (count != 33 && count != 73)) return 0;
#endif
            sync = data;
            sync_n = count;
        } else if (tag == 18) {
            if (seq || (count != 38 && count != 41)) return 0;
            if (count == 41 && (data[38] || data[39] || data[40])) return 0;
            seq = data;
        } else if (tag==24 || tag==5 || tag==20) {
            const t_u8 **p=tag==24 ? &election : tag==5 ? &legacy : &tree;
            const unsigned expected=tag==24 ? 40 : tag==5 ? 21 : 6;
            if (*p || count!=expected) ambiguous=1;
            else *p=data;
        }
        data += count;
        bytes -= count+3;
    }
#ifdef ORCHARD_PEER_EMBEDDED
    if (!sync) return 0;
    const int embedded=!seq;
    if (sync_n==73 && (sync[71] || sync[72])) return 0;
    if (!seq) {
        if (!ticks || sync_n==33) return 0;
        seq=sync+33;
    } else if (sync_n!=33 && (sync_n==55 || __builtin_memcmp(sync+33,seq,38))) {
        return 0;
    }
    if (seq[0]!=15 || seq[1]!=(sync_n==55 ? 0 : 3) || seq[2] || seq[3]!=3 ||
        orchard_aw16(seq+4)!=0xffff) return 0;
#else
    if (!sync || !seq || seq[0]!=15 || seq[1]!=3 || seq[2] || seq[3]!=3 ||
        orchard_aw16(seq+4)!=0xffff || (sync_n==73 &&
            (__builtin_memcmp(sync+33,seq,38) || sync[71] || sync[72])))
        return 0;
#endif
    orchard_aw_timing value = {0};
    value.counter = orchard_aw16(sync+29);
    value.remaining = orchard_aw16(sync+1);
    value.guard = sync[4];
    __builtin_memcpy(value.master,sync+21,6);
    value.root_claim=(t_u8)(!ambiguous && orchard_aw_root_claim(value.master,election,legacy,tree));
#ifdef ORCHARD_PEER_EMBEDDED
    if (sync_n==55) {
        value.primary_rate=primary_rate;
        if (!orchard_aw_compact(ticks,sync,seq,&value)) return 0;
    } else {
        if (embedded) value.form=OrchardAwEmbedded;
        __builtin_memcpy(value.sequence,seq+6,sizeof(value.sequence));
        value.primary_rate=primary_rate;
        value.home=orchard_aw_channels(value.sequence,home,primary_rate);
    }
#else
    __builtin_memcpy(value.sequence,seq+6,sizeof(value.sequence));
    value.primary_rate = primary_rate;
    value.home = orchard_aw_channels(value.sequence,home,primary_rate);
#endif
    // This profile cannot follow a master or a next window off channel.
    if (sync[0]!=home || sync[3]!=home || sync[28] ||
        orchard_aw16(sync+5)!=16 || orchard_aw16(sync+11)!=16 || orchard_aw16(sync+13)!=16 ||
        sync[17]!=3 || sync[18]!=3 || sync[19]!=3 || sync[20]!=3 || sync[27]!=4 ||
        !orchard_aw_consistent(&value,home))
        return 0;
    *out = value;
    return 1;
}

/* A bare sequence has no local primary-channel evidence. */
static inline int orchard_aw_decode(const t_u8 *data, unsigned bytes, t_u8 home,
                                    orchard_aw_timing *out)
{
    return orchard_aw_decode_rate(data,bytes,home,0,
#ifdef ORCHARD_PEER_EMBEDDED
                                  MNULL,
#endif
                                  out);
}

static inline int orchard_aw_interior(const orchard_aw_timing *t)
{
    const unsigned phase = (64u-t->remaining)%16;
    return phase>=2 && phase<=13;
}

/* Bounds must include RX latency and timestamp uncertainty. Only evidence
 * well inside an AW is usable. A frame alone cannot choose a schedule phase. */
static inline int orchard_aw_finish(orchard_aw_observation *out, const mlan_adapter *a,
                                   const orchard_peer_binding *link, const orchard_aw_timing *timing,
                                   t_u64 early, t_u64 late)
{
    if (!out || !timing || !orchard_neighbor(a,link) ||
        !orchard_clock_connected(a->priv[0]) ||
        a->priv[0]->curr_bss_params.bss_descriptor.channel!=link->channel ||
        !early || late<early || late-early>1000 || late>~(t_u64)0-131072 ||
        !orchard_aw_consistent(timing,link->channel) || !orchard_aw_interior(timing)) return 0;
    *out=(orchard_aw_observation){.timing=*timing,.binding=*link,.early=early,.late=late,.confirmed=0};
    return 1;
}

static inline unsigned orchard_aw_next(unsigned mask)
{
    return ((mask<<1) | (mask>>15)) & 0xffff;
}

static inline int orchard_aw_home_next(t_u16 mask, unsigned last)
{
    const unsigned past=orchard_aw_next(mask) & mask;
    return past && (!last || !(orchard_aw_next(past) & ~mask));
}

#ifdef ORCHARD_INTRA_EAW
#if !defined(ORCHARD_HOME_36) || !defined(ORCHARD_PEER_FIXTURE) || defined(ORCHARD_PEER_DEVICE)
#error Single-visit prediction is confined to the isolated Home host fixture
#endif
#endif
#ifdef ORCHARD_SINGLE_VISIT
#if !defined(ORCHARD_HOME_RECEIPTS) || !defined(ORCHARD_PEER_LATE) || !defined(ORCHARD_HOME_36) || \
    !defined(ORCHARD_RX_EVIDENCE) || defined(ORCHARD_INTRA_EAW) || \
    defined(ORCHARD_PEER_FIXTURE) == defined(ORCHARD_PEER_DEVICE)
#error Short visits require the attended receipt build and one target
#endif
#endif
#if defined(ORCHARD_INTRA_EAW) || defined(ORCHARD_SINGLE_VISIT)
#ifdef ORCHARD_PEER_EMBEDDED
/* No choice of EAW sequence offset can leave home. Do not infer this
 * from two matching arrivals: require the same entire channel plan. */
static inline int orchard_aw_continuous(const orchard_aw_timing *a,const orchard_aw_timing *b,
                                         const orchard_peer_binding *link)
{
    return a->home==0xffff && b->home==0xffff && a->form==b->form && a->guard==b->guard &&
        orchard_aw_direct_source(a,link) && orchard_aw_direct_source(b,link) &&
        !__builtin_memcmp(a->sequence,b->sequence,sizeof(a->sequence));
}
#endif
/* Two observations in one EAW. For a partial plan the samples must
 * be adjacent and the target must also be in that EAW. */
static inline int orchard_aw_same_visit(const orchard_aw_timing *a,const orchard_aw_timing *b,
                                        const orchard_peer_binding *link)
{
#ifdef ORCHARD_PEER_EMBEDDED
    if ((a->counter&3)>=2 || b->counter!=a->counter+1)
        return a->counter/4==b->counter/4 && a->counter<b->counter && a->remaining>b->remaining &&
            orchard_aw_continuous(a,b,link);
#endif
    return (a->counter&3)<2 && b->counter==a->counter+1 && a->remaining>b->remaining &&
#ifdef ORCHARD_PEER_EMBEDDED
        a->form==b->form &&
#endif
        a->home==b->home &&
        orchard_aw_direct_source(a,link) && orchard_aw_direct_source(b,link);
}
#endif

/* Normally two adjacent extended windows, in order, on the station channel.
 * The observed channel constrains possible sequence offsets. Only use the
 * next AW if *all* remaining offsets predict that channel. This is a
 * prediction, not evidence that a peer or its receiver is awake. */
static inline int orchard_aw_project_on(orchard_clock_pair *pair, const mlan_private *sta,
                                     const orchard_peer_binding *link,
                                     const orchard_aw_observation *a, const orchard_aw_observation *b,
                                     t_u32 ppm, t_u64 worst_ns, orchard_aw_grant *out,t_u32 inside_main)
{
#ifdef ORCHARD_INTRA_EAW
    const int single=a && b && orchard_aw_same_visit(&a->timing,&b->timing,link);
#elif defined(ORCHARD_SINGLE_VISIT)
    const int single=inside_main && a && b && orchard_aw_same_visit(&a->timing,&b->timing,link);
#else
    enum { single=0 };
#endif
    if (!pair || !sta || !a || !b || !out || !ppm || ppm>1000 || !worst_ns ||
        !orchard_neighbor(sta->adapter,link) || !orchard_clock_connected(sta) ||
        sta->curr_bss_params.bss_descriptor.channel!=link->channel ||
        !orchard_aw_same_peer(&a->binding,link) || !orchard_aw_same_peer(&b->binding,link) ||
        !a->early || a->late>=b->early || a->early>a->late || b->early>b->late ||
        a->late-a->early>1000 || b->late-b->early>1000 ||
        !orchard_aw_consistent(&a->timing,link->channel) ||
        !orchard_aw_consistent(&b->timing,link->channel) ||
        !orchard_aw_interior(&a->timing) || !orchard_aw_interior(&b->timing) ||
        a->timing.guard!=b->timing.guard ||
#ifdef ORCHARD_PEER_EMBEDDED
        a->timing.form!=b->timing.form ||
#endif
        b->late>~(t_u64)0-131072 || b->late-a->early>131072 ||
        pair->issued!=2 || !pair->io[1].sample.tsf_us ||
        a->confirmed<a->late || a->confirmed>=b->early || b->confirmed<b->late ||
        pair->io[1].sample.tsf_us < b->confirmed ||
        __builtin_memcmp(a->timing.master,b->timing.master,6) ||
        __builtin_memcmp(a->timing.sequence,b->timing.sequence,sizeof(a->timing.sequence)) ||
        (!single && (((a->timing.counter/4+1)&0x3fff)!=b->timing.counter/4 ||
                     !orchard_aw_home_next(b->timing.home,(b->timing.counter&3)==3)))) return 0;
    // The down counter is in TU. Allow a full tick of error on each
    // observation plus drift, with separate, inward-rounded guard bands.
    const unsigned elapsed=((single ? 0u : 64u)+a->timing.remaining-b->timing.remaining)*1024;
    const unsigned slack=2048+(elapsed*ppm+999999)/1000000;
    if (b->early-a->late>elapsed+slack || b->late-a->early+slack<elapsed) return 0;
    const unsigned next=((b->timing.remaining-1)%16+1)*1024;
    const unsigned border=(1u+b->timing.guard)*1024 + (32768u*ppm+999999)/1000000;
    const t_u64 open=b->late+next+border, close=b->early+next+16384-border;
    if (close<=open) return 0;
    orchard_aw_grant nextGrant = {0};
    nextGrant.peer = *link;
    __builtin_memcpy(nextGrant.master,b->timing.master,6);
    if (!orchard_pair_project_on(pair,sta,open,close,ppm,worst_ns,&nextGrant.slot,inside_main)) return 0;
    *out = nextGrant;
    return 1;
}

static inline int orchard_aw_project(orchard_clock_pair *pair,const mlan_private *sta,
        const orchard_peer_binding *link,const orchard_aw_observation *a,const orchard_aw_observation *b,
        t_u32 ppm,t_u64 worst_ns,orchard_aw_grant *out)
{
    return orchard_aw_project_on(pair,sta,link,a,b,ppm,worst_ns,out,MFALSE);
}
