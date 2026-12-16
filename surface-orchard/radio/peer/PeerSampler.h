// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTimebase.h"

/* One zero-initialized, nonmoving allocation per measurement, not on a
 * kernel stack. Retain through queue cleanup. Serialize with the MLAN owner;
 * a completion may run inside the command lock and must never submit work. */
static inline int orchard_clock_completed(const mlan_private *sta, orchard_clock_io *op,
                                          const mlan_ioctl_req *request, mlan_status status)
{
    if (!op || request != &op->request || op->sample.request != request ||
        status == MLAN_STATUS_PENDING)
        return 0;
    /* Consume an unsuccessful completion too. Only a nonzero stamp indicates success. */
    orchard_clock_finish(sta, &op->sample, request, op->sample.token, status);
    return 1;
}

/* Only between dispatches or at the main owner's drain point, never in a
 * completion. A returned command buffer alone is not ownership of MLAN. */
static inline int orchard_commands_drained(mlan_adapter *a,t_u32 inside_main)
{
    if (!a || a->mlan_processing!=inside_main)
        return 0;
    const mlan_pcie_card *bus = a->pcard_pcie;
    return a->card_type == CARD_TYPE_PCIE8897 && a->pcard_info && bus && bus->reg &&
        !bus->reg->use_adma && bus->cmdrsp_buf && !bus->cmd_buf && !a->cmd_sent && !a->curr_cmd &&
        !a->cmd_resp_received && !a->cmd_timer_is_set && !a->surprise_removed && !a->pending_clean &&
        !util_peek_list(a->pmoal_handle, &a->cmd_pending_q, MNULL, MNULL) &&
        util_peek_list(a->pmoal_handle, &a->cmd_free_q, MNULL, MNULL);
}

static inline int orchard_clock_idle(mlan_adapter *a)
{
    return orchard_commands_drained(a,MFALSE);
}

static inline int orchard_clock_prepare(const mlan_private *sta, orchard_clock_io *op, t_ptr token,
                                         t_u32 inside_main)
{
    if (!op || !token || op->request.reserved_1 || op->sample.before_ns || !orchard_clock_connected(sta) ||
        !orchard_commands_drained(sta->adapter,inside_main))
        return 0;
    mlan_ioctl_req *request = &op->request;
    request->reserved_1 = token;
    request->req_id = MLAN_IOCTL_MISC_CFG;
    request->action = MLAN_ACT_GET;
    request->bss_index = 0;
    request->pbuf = (t_u8 *)&op->result;
    request->buf_len = sizeof(op->result);
    op->result.sub_command = MLAN_OID_MISC_GET_TSF;
    return orchard_clock_begin(sta, &op->sample, request);
}

static inline int orchard_clock_issue(const mlan_private *sta, orchard_clock_io *op, t_ptr token)
{
    if (!orchard_clock_prepare(sta,op,token,MFALSE)) return 0;
    mlan_ioctl_req *request=&op->request;
    mlan_status status = mlan_ioctl(sta->adapter, request);
    if (status == MLAN_STATUS_PENDING)
        return 1;
    orchard_clock_completed(sta, op, request, status);
    return op->sample.tsf_us != 0;
}
