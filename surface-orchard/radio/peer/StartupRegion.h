// SPDX-License-Identifier: GPL-2.0-only
#pragma once

/* Called only after the command, port, length, and sequence all match.
 * Preserve the actual firmware result for wlan_process_cmdresp_error.
 * Never accept a channel table or a write through the unsupported path. */
static inline int orchard_region_unsupported(const mlan_adapter *a,const cmd_ctrl_node *cmd,
                                            const t_u8 *s,const t_u8 *r,unsigned sent,unsigned got)
{
    if (a->card_type!=CARD_TYPE_PCIE8897 || a->hw_status!=WlanHardwareStatusInitializing ||
        cmd->priv!=a->priv[0] || cmd->cmd_no!=HostCmd_CMD_CHAN_REGION_CFG ||
        orchard_read16(r+6)!=HostCmd_RESULT_NOT_SUPPORT || orchard_read16(s+6) ||
        sent!=S_DS_GEN+sizeof(HostCmd_DS_CHAN_REGION_CFG) ||
        orchard_read16(s+S_DS_GEN)!=HostCmd_ACT_GEN_GET || s[S_DS_GEN+2]) return 0;
    return got==S_DS_GEN ||
           ((got==S_DS_GEN+2 || (got==sent && !r[S_DS_GEN+2])) &&
            orchard_read16(r+S_DS_GEN)==HostCmd_ACT_GEN_GET);
}

/* High byte: last validation boundary. Low word: locally queued opcode.
 * No packet, address, tag or untrusted result is published. */
static inline int orchard_start_mark(mlan_adapter *a,unsigned stage)
{
    const unsigned opcode=a->curr_cmd ? a->curr_cmd->cmd_no : 0;
    __atomic_store_n(&a->orchard_start_note,(stage<<24)|(opcode&0xffffu),__ATOMIC_RELEASE);
    return stage==6 || stage==7;
}
