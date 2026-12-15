// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "StationTimebase.h"

/* Inspect only at the end of the main worker, outside its lock. Never
 * issue work inside the command lock; mlan_ioctl acquires it itself. */
static inline int orchard_tsf_drained(mlan_adapter *a)
{
    wlan_request_cmd_lock(a);
    const int ready=a->pcard_pcie->cmdrsp_buf && !a->pcard_pcie->cmd_buf &&
        !a->cmd_sent && !a->curr_cmd && !a->cmd_resp_received && !a->cmd_timer_is_set &&
        !util_peek_list(a->pmoal_handle,&a->cmd_pending_q,MNULL,MNULL) &&
        util_peek_list(a->pmoal_handle,&a->cmd_free_q,MNULL,MNULL);
    wlan_release_cmd_lock(a);
    return ready;
}

static inline int orchard_tsf_worker(mlan_adapter *a)
{
    t_u32 generation=0;
    orchard_tsf_trial *t=orchard_tsf_owner(a,&generation);
    if (!t) return 0;
    const t_u32 phase=orchard_tsf_phase(t);
    if (phase!=ORCHARD_TSF_READY && phase!=ORCHARD_TSF_DONE1 && phase!=ORCHARD_TSF_DONE2)
        return 0;
    const int first=phase==ORCHARD_TSF_READY;
    t_u64 now=0;
    if (generation!=t->generation || !orchard_tsf_link(a,t,first) || !orchard_tsf_drained(a) ||
        !a->callbacks.moal_get_boot_ktime ||
        a->callbacks.moal_get_boot_ktime(a->pmoal_handle,&now)!=MLAN_STATUS_SUCCESS ||
        now<t->armed || now-t->armed>65000000 || !orchard_tsf_link(a,t,0)) {
        orchard_tsf_move(t,phase,ORCHARD_TSF_FAILED);
        return 0;
    }
    if (!first) {
        const orchard_tsf_io *prior=&t->io[phase==ORCHARD_TSF_DONE2];
        if (now<=prior->after || prior->after-prior->before>1000000) {
            orchard_tsf_move(t,phase,ORCHARD_TSF_SLOW);
            return 0;
        }
        if (phase==ORCHARD_TSF_DONE2) {
            orchard_tsf_move(t,phase,orchard_tsf_compare(&t->io[0],&t->io[1]));
            return 0;
        }
    }
    const unsigned index=!first;
    const t_u32 pending=first ? ORCHARD_TSF_FIRST : ORCHARD_TSF_SECOND;
    orchard_tsf_io *io=&t->io[index];
    mlan_ioctl_req *r=&io->request;
    if (io->before || io->after || r->pbuf || io->data.param.misc_tsf) {
        orchard_tsf_move(t,phase,ORCHARD_TSF_FAILED);
        return 0;
    }
    r->req_id=MLAN_IOCTL_MISC_CFG;
    r->action=MLAN_ACT_GET;
    r->bss_index=0;
    r->reserved_1=(t_ptr)(index+1);
    r->pbuf=(t_u8 *)&io->data;
    r->buf_len=sizeof(io->data);
    io->data.sub_command=MLAN_OID_MISC_GET_TSF;
    io->before=now;
    if (!orchard_tsf_move(t,phase,pending)) return 0;
    if (mlan_ioctl(a,r)==MLAN_STATUS_PENDING) return 1;
    orchard_tsf_move(t,pending,ORCHARD_TSF_FAILED);
    return 0;
}
