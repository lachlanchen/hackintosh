// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerCommand.h"
#include "PeerMailbox.h"

/* MLAN's stock completion sets the output length without validating a
 * list. For the secondary BSS require the full typed request echo. A
 * header-only success is *not* evidence of installed membership. */
static inline int orchard_group_reply(mlan_private *priv,const HostCmd_DS_COMMAND *reply,
                                       const mlan_ioctl_req *request)
{
    mlan_adapter *a=priv ? priv->adapter : MNULL;
    if (!a || priv->bss_index!=1 || priv->port_open || priv->media_connected ||
        a->mlan_processing!=MTRUE) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !p->original || __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE)) return 0;
    orchard_group_io *io=&p->groups;
    if (__atomic_load_n(&io->phase,__ATOMIC_ACQUIRE)!=OrchardGroupIssued ||
        !io->probe || p->token!=io->probe || !orchard_group_request(io,request)) return 0;
    const t_u8 *sent=orchard_command_pair(priv,reply,request,HostCmd_CMD_MAC_MULTICAST_ADR,
                                          S_DS_GEN+sizeof(HostCmd_DS_MAC_MULTICAST_ADR));
    if (!sent || !orchard_same_association(a,p->link) ||
        a->curr_cmd->orchard_association!=p->link ||
        !orchard_data_current(a,priv,p->generation) ||
        orchard_read16(sent)!=HostCmd_ACT_GEN_SET ||
        orchard_read16(sent+2)!=io->sending.entries.count ||
        __builtin_memcmp(sent+4,io->sending.entries.mac,sizeof(io->sending.entries.mac)) ||
        __builtin_memcmp(sent,&reply->params.mc_addr,sizeof(reply->params.mc_addr))) return 0;
    t_u32 expected=OrchardGroupIssued;
    return __atomic_compare_exchange_n(&io->phase,&expected,OrchardGroupEcho,0,
                                        __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
