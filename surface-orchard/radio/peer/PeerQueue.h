// SPDX-License-Identifier: GPL-2.0-only
#pragma once

enum orchard_pair_state {
    ORCHARD_PAIR_WAIT,       /* Retain storage; never block the worker. */
    ORCHARD_PAIR_SUBMITTED,  /* Owner must dispatch the normal main loop. */
    ORCHARD_PAIR_READY,      /* The requested sequence drained. */
    ORCHARD_PAIR_RETIRED,    /* Drained, or no request accepted. */
    ORCHARD_PAIR_DUE         /* Internal: the owner may prepare one GET. */
};

static inline int orchard_clock_now(const mlan_adapter *a, t_u64 *ns)
{
    return a->callbacks.moal_get_boot_ktime &&
        a->callbacks.moal_get_boot_ktime(a->pmoal_handle, ns) == MLAN_STATUS_SUCCESS && *ns;
}

/* Only between dispatches or at the main owner's drain point, never in a
 * completion. A returned command buffer alone is not ownership of MLAN. */
static inline int orchard_commands_drained(mlan_adapter *a,t_u32 inside_main)
{
    if (!a || a->mlan_processing!=inside_main)
        return 0;
    const mlan_pcie_card *bus = a->pcard_pcie;
    if (a->card_type!=CARD_TYPE_PCIE8897 || !a->pcard_info || !bus || !bus->reg ||
        bus->reg->use_adma || a->surprise_removed || a->pending_clean)
        return 0;
#ifdef ORCHARD_ROLE_SURVEY
    if (inside_main!=MTRUE || !a->pmlan_cmd_lock) return 0;
    wlan_request_cmd_lock(a);
#endif
    const int ready=bus->cmdrsp_buf && !bus->cmd_buf && !a->cmd_sent && !a->curr_cmd &&
        !a->cmd_resp_received && !a->cmd_timer_is_set &&
        !util_peek_list(a->pmoal_handle, &a->cmd_pending_q, MNULL, MNULL) &&
        util_peek_list(a->pmoal_handle, &a->cmd_free_q, MNULL, MNULL);
#ifdef ORCHARD_ROLE_SURVEY
    wlan_release_cmd_lock(a);
#endif
    return ready;
}
