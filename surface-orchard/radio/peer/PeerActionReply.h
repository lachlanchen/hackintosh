// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerCommand.h"
#include "PeerMailbox.h"

/* No generic management IOCTL on the peer slot. Even the current command
 * must match the original wire body, connection, action and returned mask. */
static inline int orchard_action_reply(mlan_private *priv,const HostCmd_DS_COMMAND *reply,
                                       const mlan_ioctl_req *request)
{
    mlan_adapter *a=priv ? priv->adapter : MNULL;
    if (!a || priv->bss_index!=1 || priv->mgmt_frame_passthru_mask ||
        priv->port_open || priv->media_connected || a->mlan_processing!=MTRUE) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !p->original || __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE)) return 0;
    orchard_action_io *io=&p->prediction.filter;
    t_u32 expected=__atomic_load_n(&io->phase,__ATOMIC_ACQUIRE);
    const unsigned step=expected>>8;
    if ((expected&255)!=OrchardActionSent || io->probe!=p->token ||
        !orchard_action_request(io,step,request)) return 0;
    _Static_assert(sizeof(HostCmd_DS_RX_MGMT_IND)==6,"Unexpected management command");
    const t_u8 *sent=orchard_command_pair(priv,reply,request,HostCmd_CMD_RX_MGMT_IND,
                                          S_DS_GEN+sizeof(HostCmd_DS_RX_MGMT_IND));
    const unsigned selected=step==OrchardActionInstall || step==OrchardActionInspect ||
                            step==OrchardActionRecover;
    if (!sent || !orchard_same_association(a,p->link) || a->curr_cmd->orchard_association!=p->link ||
        !orchard_data_current(a,priv,p->generation) ||
        orchard_read16(sent)!=(orchard_action_set(step) ? HostCmd_ACT_GEN_SET : HostCmd_ACT_GEN_GET) ||
        orchard_read16(sent+2)!=io->body[step].mask || orchard_read16(sent+4) ||
        wlan_le32_to_cpu(reply->params.rx_mgmt_ind.mgmt_subtype_mask)!=
            (selected ? OrchardActionMask : 0)) return 0;
    return __atomic_compare_exchange_n(&io->phase,&expected,orchard_action_state(step,OrchardActionEcho),0,
                                        __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
