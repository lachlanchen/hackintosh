// SPDX-License-Identifier: GPL-2.0-only
#pragma once

/* One instance in the zeroed, nonmoving MLAN host context. Both ioctl
 * requests and their result buffers survive cancellation and late replies.
 * Only the main worker can start a command or publish a final result. */
enum {
    ORCHARD_TSF_IDLE, ORCHARD_TSF_ARMING, ORCHARD_TSF_READY,
    ORCHARD_TSF_FIRST, ORCHARD_TSF_DONE1, ORCHARD_TSF_SECOND, ORCHARD_TSF_DONE2, ORCHARD_TSF_COMPLETING,
    ORCHARD_TSF_FAILED, ORCHARD_TSF_SLOW, ORCHARD_TSF_DISAGREE, ORCHARD_TSF_MATCH
};
typedef struct {
    mlan_ioctl_req request;
    t_u64 before, after;
    // MLAN's union ends in variable-length members for other commands.
    // This request only uses the fixed GET_TSF body, with no appended TLVs.
    mlan_ds_misc_cfg data;
} orchard_tsf_io;
typedef struct {
    t_u32 phase, generation;
    t_u64 armed;
    t_u8 ap[6], local[6], country[3], channel;
    orchard_tsf_io io[2];
} orchard_tsf_trial;

static inline t_u32 orchard_tsf_phase(const orchard_tsf_trial *t)
{
    return __atomic_load_n(&t->phase,__ATOMIC_ACQUIRE);
}

static inline int orchard_tsf_move(orchard_tsf_trial *t,t_u32 from,t_u32 to)
{
    return __atomic_compare_exchange_n(&t->phase,&from,to,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

static inline int orchard_tsf_arm(orchard_tsf_trial *t,t_u32 generation,t_u64 now)
{
    if (!generation || generation==~(t_u32)0 || !now ||
        !orchard_tsf_move(t,ORCHARD_TSF_IDLE,ORCHARD_TSF_ARMING)) return 0;
    t->generation=generation;
    t->armed=now;
    __atomic_store_n(&t->phase,ORCHARD_TSF_READY,__ATOMIC_RELEASE);
    return 1;
}

static inline int orchard_tsf_valid(const orchard_tsf_io *io,unsigned index)
{
    const mlan_ioctl_req *r=&io->request;
    return r->req_id==MLAN_IOCTL_MISC_CFG && r->action==MLAN_ACT_GET && !r->bss_index &&
        r->reserved_1==(t_ptr)(index+1) && !r->status_code && !r->buf_len_needed &&
        r->pbuf==(const t_u8 *)&io->data && r->buf_len==sizeof(io->data) &&
        io->data.sub_command==MLAN_OID_MISC_GET_TSF;
}

/* Called inside the MLAN command completion. No locks, dispatch or reuse.
 * The MLAN command and PCIe response are still owned by the caller here. */
static inline int orchard_tsf_complete(orchard_tsf_trial *t,const mlan_ioctl_req *r,
                                      mlan_status status,t_u32 generation,t_u64 now)
{
    if (r!=&t->io[0].request && r!=&t->io[1].request) return 0;
    const unsigned i=r==&t->io[1].request;
    const t_u32 pending=i ? ORCHARD_TSF_SECOND : ORCHARD_TSF_FIRST;
    if (!orchard_tsf_move(t,pending,ORCHARD_TSF_COMPLETING)) return 1;
    orchard_tsf_io *io=&t->io[i];
    if (status!=MLAN_STATUS_SUCCESS || t->generation!=generation || !orchard_tsf_valid(io,i) ||
        r->data_read_written!=__builtin_offsetof(mlan_ds_misc_cfg,param.misc_tsf)+sizeof(t_u64) ||
        !io->data.param.misc_tsf || io->data.param.misc_tsf==~(t_u64)0 ||
        !io->before || now<=io->before || now<t->armed || now-t->armed>65000000) {
        orchard_tsf_move(t,ORCHARD_TSF_COMPLETING,ORCHARD_TSF_FAILED);
        return 1;
    }
    io->after=now;
    orchard_tsf_move(t,ORCHARD_TSF_COMPLETING,i ? ORCHARD_TSF_DONE2 : ORCHARD_TSF_DONE1);
    return 1;
}

/* Like PeerTimebase, use outward rounding, 1 us quantization and a
 * conservative 1000 ppm limit. These are eligibility limits, not a
 * measured oscillator accuracy or a clock for a received packet. */
static inline t_u32 orchard_tsf_compare(const orchard_tsf_io *a,const orchard_tsf_io *b)
{
    if (!a->before || a->before>=a->after || a->after>=b->before || b->before>=b->after ||
        b->after-a->before>65000000 || a->after-a->before>1000000 ||
        b->after-b->before>1000000) return ORCHARD_TSF_SLOW;
    const t_u64 first=a->data.param.misc_tsf, second=b->data.param.misc_tsf;
    if (!first || second<=first || second==~(t_u64)0 || second-first>65535)
        return ORCHARD_TSF_DISAGREE;
    const t_u64 delta=second-first;
    return (delta-1)*999<=b->after-a->before && (delta+1)*1001>=b->before-a->after ?
           ORCHARD_TSF_MATCH : ORCHARD_TSF_DISAGREE;
}

/* Status ABI: only final durations and a delta. No absolute clock, network
 * identity, channel or host buffer addresses cross the client boundary. */
static inline void orchard_tsf_status(const orchard_tsf_trial *t,t_u32 generation,t_u64 out[4])
{
    out[0]=out[1]=out[2]=out[3]=0;
    const t_u32 state=orchard_tsf_phase(t);
    if (state==ORCHARD_TSF_IDLE) return;
    if (state==ORCHARD_TSF_ARMING) { out[0]=1; return; }
    if (!generation || t->generation!=generation || state==ORCHARD_TSF_FAILED) { out[0]=2; return; }
    if (state<ORCHARD_TSF_FAILED) { out[0]=1; return; }
    if (state==ORCHARD_TSF_SLOW) { out[0]=3; return; }
    if (state==ORCHARD_TSF_DISAGREE) { out[0]=4; return; }
    if (state!=ORCHARD_TSF_MATCH) { out[0]=2; return; }
    out[0]=5;
    out[1]=t->io[0].after-t->io[0].before;
    out[2]=t->io[1].after-t->io[1].before;
    out[3]=t->io[1].data.param.misc_tsf-t->io[0].data.param.misc_tsf;
}
