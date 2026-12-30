// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#ifndef ORCHARD_PEER_CORE
#error "No peer mailbox on a station-only build"
#endif
#ifdef ORCHARD_HOST_MAILBOX
#include "PeerHome.h"
#include "PeerSecondaryHost.h"
#include "PeerRegistration.h"
#include "PeerPublication.h"
#include "PeerOutbox.h"
#include "PeerGroupIO.h"
#include "PeerChange.h"
#include "PeerEvidence.h"
#include "PeerPhaseIO.h"
#include "PeerEndLease.h"
#include "PeerManagement.h"
#include "PeerActionIO.h"
#ifdef ORCHARD_PEER_FOLLOW
#ifndef ORCHARD_PEER_LATCH
#error "Follow requires paired firmware clocks"
#endif
#include "PeerFollow.h"
#endif

#ifdef ORCHARD_PEER_LATCH
#if !defined(ORCHARD_PEER_INTENT) || !defined(ORCHARD_PEER_FUSION)
#error "Secondary TSF is limited to the isolated sync-demand driver"
#endif
// One unique command address per edge. No request points into a packet,
// station timing allocation, or memory supplied from outside this owner.
enum { OrchardLatchBase=12, OrchardLatchCount=4 };
enum { OrchardLatchEmpty, OrchardLatchSent, OrchardLatchEcho, OrchardLatchDone, OrchardLatchFailed };
typedef struct {
    mlan_ioctl_req request;
    t_u32 body,state;
    t_u64 before_ns,after_ns,us;
} orchard_peer_latch;
#endif

// Readable from the off-gate pump. No address, frame or timestamps.
enum {
    OrchardHomeQueued=1u, OrchardHomeOpened=2u, OrchardHomePacket=4u,
    OrchardHomeApple=8u, OrchardHomeTimed=16u
};
#ifdef ORCHARD_RX_EVIDENCE
// Aggregate rejection reasons, never a source of authority for a frame.
enum {
    OrchardHomeNoRadio=32u, OrchardHomeIntegrity=64u, OrchardHomeNoStamp=128u
};
#endif
#ifdef ORCHARD_RX_QUALITY
#if !defined(ORCHARD_HOME_RECEIPTS) || !defined(ORCHARD_RX_EVIDENCE) || !defined(ORCHARD_PEER_TRY_SESSION)
#error "Receive diagnostics require the isolated session and home receipt format"
#endif
// One atomic publication with NoStamp, above both station receipt masks.
enum {
    OrchardTimeAbsent=1u<<24, OrchardTimeFormat=2u<<24,
    OrchardTimeBounds=4u<<24, OrchardTimePosition=8u<<24
};
#endif

/* Mutable only by the phase owner. Single attempt per registration. */
typedef struct {
    orchard_prediction_slot target;
    t_u32 home;
    t_u32 ppm;
    t_u64 worst_ns,last_ns,confirmed_ns,policy,latest,device_ns,device_period,clock_generation;
    t_u64 cross_serial,cross_after;
    orchard_peer_binding peer;
    orchard_peer_registration registration;
    orchard_rx_latch latches[2]; /* gate writes only while owning the phase */
    orchard_aw_pending pending;
    orchard_management management;
    orchard_action_io filter;
    orchard_aw_observation samples[2];
    orchard_clock_pair calibration;
    /* Completion addresses must stay unique across cancellation and late
     * replies. Never use this allocation on the kernel stack. */
    orchard_clock_pair anchors[2];
    orchard_phase_io local;
    /* Optional, immutable host binding. A wake is not a clock sample. */
    void (*wake)(void *,t_ptr,t_u64,t_u64,t_u64);
    void *wake_context;
    orchard_cross_event witnesses[2];
#ifdef ORCHARD_PEER_LATCH
    orchard_peer_latch edges[OrchardLatchCount];
    t_u32 measure;
#ifdef ORCHARD_PEER_FOLLOW
    orchard_follower follow;
#endif
#endif
    t_u32 clock_active;
    t_u8 country[COUNTRY_CODE_LEN],count,bracketed;
} orchard_prediction;

// The gate and the serialized station owner both hold OrchardPredictOwned
// here. Read only the published measurement, never an MLAN adapter field.
static inline int orchard_witness_ready(const orchard_prediction *s,unsigned window,
                      const orchard_cross_event *x,const orchard_cross_event *y,t_u64 now)
{
    if (!s->bracketed || s->count>=2 || window!=s->count+1u || now<s->last_ns ||
        __atomic_load_n(&s->clock_active,__ATOMIC_ACQUIRE)) return 0;
    const orchard_clock_pair *pair=&s->anchors[s->count];
    return pair->issued==1 && !pair->discard && !pair->consumed &&
        orchard_aw_same_peer(&s->peer,&x->binding) && orchard_aw_same_peer(&s->peer,&y->binding) &&
        x->serial>s->cross_serial && x->serial<y->serial && x->generation &&
        x->generation==y->generation && (!s->count || s->clock_generation==x->generation) &&
        x->stamp.period_ns==y->stamp.period_ns && x->stamp.period_ns==s->pending.stamp.period_ns &&
        (!s->count || s->device_period==x->stamp.period_ns) &&
        x->before_ns>pair->io[0].sample.after_ns && x->before_ns<x->after_ns &&
        x->after_ns<y->before_ns && y->before_ns<y->after_ns && y->after_ns<=now;
}
#endif

/* Fixed addresses for all three reads. A callback never dereferences a
 * station request or follows the request's private pointer to find an owner.
 * Publish the immutable bindings before enabling callbacks; retire the storage
 * only after both the worker AND all MLAN callbacks have drained. */
typedef struct {
    const mlan_ioctl_req *request[3];
    void *owner;
    int (*finish)(void *, void *, const mlan_ioctl_req *, mlan_status);
    t_u32 active, cancelled;
} orchard_mailbox;

typedef struct {
    struct _mlan_adapter *owner;
    t_u64 epoch[2], association, start_ns;
    t_ptr token;
    t_u8 local[2][MLAN_MAC_ADDR_LENGTH], bssid[MLAN_MAC_ADDR_LENGTH], channel;
    mlan_ioctl_req req[3];
    mlan_ds_bss result[3];
    unsigned issued, completed, discard;
} orchard_identity;

#ifdef ORCHARD_HOST_MAILBOX
enum { OrchardWatchOff, OrchardWatchRequested, OrchardWatchReading,
       OrchardWatchMatched, OrchardWatchStopped };

/* A third triple observes continuity after the first local edge. Never
 * replace the two registration records or recycle their request buffers. */
typedef struct {
    orchard_mailbox box;
    orchard_identity reads;
    orchard_peer_registration result;
    orchard_window_edge edge;
    orchard_end_lease lease;
    orchard_boundary boundary;
    orchard_clock_pair clocks;
    orchard_management_stamp end;
    t_u32 wake_sent;
    t_u64 requested_ns,last_ns;
    unsigned state;
} orchard_window_watch;
#endif

typedef struct orchard_probe {
    orchard_mailbox box;
    orchard_identity reads;
#ifdef ORCHARD_HOST_MAILBOX
    const orchard_secondary *startup;
    const struct orchard_probe *original;
#ifdef ORCHARD_PEER_STATION
    t_u8 station[6]; /* copied once, before release publication */
#endif
    orchard_peer_registration result;
    orchard_publication publication;
    orchard_outbox outbox;
    orchard_group_io groups;
    orchard_peer_frame_copy incoming; /* borrowed only on the serialized RX stack */
    unsigned receiving;
    t_u16 out_sequence; /* only the serialized MLAN worker advances this */
    orchard_change change;
    orchard_prediction prediction;
    orchard_window_watch watch;
    t_u64 bound_ns;
#ifdef ORCHARD_PEER_DEMAND
    // One offer, one typed family request. No ioctl or other borrowed
    // state crosses from the Apple queue to the firmware worker.
    t_u64 family_ns; /* 0: no port, all ones: offered, otherwise request time */
    t_u64 held_ns;
    t_ptr held_token;
#endif
#endif
    unsigned retired;
    t_u32 armed, observation;
    t_u64 generation[2], link, requested_ns;
    t_ptr token;
} orchard_probe;

int orchard_host_probe_bind(orchard_probe *probe);
#ifdef ORCHARD_PEER_LATE
int orchard_host_desktop_mark(const orchard_probe *,void *,t_ptr);
#ifdef ORCHARD_PEER_JOIN
void orchard_host_connect_event(void *,unsigned,t_ptr);
unsigned orchard_host_join_refusal(const orchard_probe *,void *,t_ptr);
#endif
#endif
int orchard_host_probe_arm(orchard_probe *probe,void *adapter,t_ptr token);
#ifdef ORCHARD_PEER_STATION
int orchard_host_probe_after_set(orchard_probe *,void *,t_ptr,const t_u8 station[6]);
#endif
#ifdef ORCHARD_PEER_LATE
/* The gate holds the connection lock when it publishes this value. No
 * firmware slot, timer or peer worker is owned before the desktop grant. */
typedef struct {
    t_u64 published;
    t_ptr token;
    t_u8 confirmed, station[6];
} orchard_desktop_join;

static inline int orchard_desktop_note(orchard_desktop_join *join,const orchard_probe *p,
                                       void *adapter,t_ptr token,t_u64 now,const t_u8 *address)
{
    if (!join) return 0;
    __builtin_memset(join,0,sizeof(*join));
    if (!now || now==~(t_u64)0 || !orchard_host_desktop_mark(p,adapter,token)) return 0;
    join->published=now;
    join->token=token;
    if (address) {
        join->confirmed=1;
        __builtin_memcpy(join->station,address,sizeof(join->station));
    }
    return 1;
}

static inline int orchard_desktop_arm(const orchard_desktop_join *join,orchard_probe *p,
                                     void *adapter,t_ptr token,t_u64 grant,t_u64 now)
{
    t_u64 empty=0;
    if (!join || !join->published || join->token!=token || grant<join->published ||
        now<grant || now==~(t_u64)0 || now-grant>=5000000000ULL ||
        !orchard_host_desktop_mark(p,adapter,token) ||
        !__atomic_compare_exchange_n(&p->family_ns,&empty,~(t_u64)0,0,
                                     __ATOMIC_RELEASE,__ATOMIC_RELAXED)) return 0;
    return join->confirmed ? orchard_host_probe_after_set(p,adapter,token,join->station)
                           : orchard_host_probe_arm(p,adapter,token);
}
#endif
unsigned orchard_host_probe_history(const orchard_probe *probe,const void *adapter,t_ptr token);
#ifdef ORCHARD_HOST_MAILBOX
int orchard_host_probe_renew(orchard_probe *fresh,const orchard_probe *initial,
                             void *adapter,t_ptr token,t_u64 bound_ns);
int orchard_host_probe_read(const orchard_probe *probe,const void *adapter,t_ptr token,
                            t_u64 now,orchard_peer_registration *result);
int orchard_host_clock_arm(orchard_probe *probe,void *adapter,t_ptr token);
int orchard_host_clock_return(orchard_probe *probe,void *adapter,
                              const mlan_ioctl_req *request,mlan_status status);
typedef int (*orchard_input_sink)(void *,const orchard_peer_registration *,
                                  const orchard_peer_frame_copy *,int (*)(void *),void *);
void orchard_host_defer_rx(void *adapter);
int orchard_host_delivery(orchard_probe *,void *,void *,const mlan_buffer *,orchard_input_sink);
#endif

enum { ORCHARD_UNOBSERVED, ORCHARD_MATCHED, ORCHARD_REJECTED };

static inline void orchard_host_probe_abort(orchard_probe *probe)
{
    if (probe && __atomic_load_n(&probe->armed,__ATOMIC_ACQUIRE)) {
        __atomic_store_n(&probe->box.cancelled,1,__ATOMIC_RELEASE);
#ifdef ORCHARD_HOST_MAILBOX
        orchard_group_close(&probe->groups.queue);
        orchard_end_cancel(&probe->watch.lease);
#endif
    }
}

enum { ORCHARD_FOREIGN, ORCHARD_STALE, ORCHARD_DELIVERED };

static inline void orchard_mailbox_cancel(orchard_mailbox *box)
{
    if (box) __atomic_store_n(&box->cancelled,1,__ATOMIC_RELEASE);
}

static inline int orchard_mailbox_complete(orchard_mailbox *box,void *adapter,
                                            const mlan_ioctl_req *request,mlan_status status)
{
    if (!box || !request) return ORCHARD_FOREIGN;
    unsigned i=0;
    while (i<3 && request!=box->request[i]) ++i;
    if (i==3) return ORCHARD_FOREIGN;
    t_u32 wanted=i+1;
    if (status==MLAN_STATUS_PENDING || !__atomic_compare_exchange_n(&box->active,&wanted,4,0,
            __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return ORCHARD_STALE;
    /* May be inside the command lock: no scheduling, queue reads or release.
     * An unrecognized return keeps its slot outstanding for the real owner. */
    int ok=box->finish && box->finish(box->owner,adapter,request,status);
    if (!ok) orchard_mailbox_cancel(box);
    __atomic_store_n(&box->active,ok ? 0 : i+1,__ATOMIC_RELEASE);
    return ok ? ORCHARD_DELIVERED : ORCHARD_STALE;
}
