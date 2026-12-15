// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "StationClock.h"
#include "PeerCommand.h"

static inline orchard_tsf_trial *orchard_tsf_owner(mlan_adapter *a,t_u32 *generation)
{
    if (!a || !a->callbacks.orchard_clock_owner) return MNULL;
    return (orchard_tsf_trial *)a->callbacks.orchard_clock_owner(a->pmoal_handle,generation);
}

static inline int orchard_tsf_link(mlan_adapter *a,orchard_tsf_trial *t,int first)
{
    const mlan_private *s=a->priv[0];
    const t_u8 zero[6]={0};
    t_u32 generation=0;
    if (!t || a->mlan_processing!=MTRUE || !s || s->adapter!=a ||
        a->priv_num!=1 || s->bss_index || s->bss_type!=MLAN_BSS_TYPE_STA ||
        s->bss_role!=MLAN_BSS_ROLE_STA || s->bss_num || s->bss_virtual ||
        s->frame_type!=MLAN_DATA_FRAME_TYPE_ETH_II || a->card_type!=CARD_TYPE_PCIE8897 ||
        !a->pcard_info || !a->pcard_pcie || !a->pcard_pcie->reg || a->pcard_pcie->reg->use_adma ||
        a->surprise_removed || a->pending_clean || a->hw_status!=WlanHardwareStatusReady ||
        a->radio_on!=MTRUE || a->hs_activated || a->scan_processing || a->remain_on_channel ||
        a->ps_state!=PS_STATE_AWAKE || a->tx_lock_flag || s->tx_pause || a->enable_net_mon ||
        s->media_connected!=MTRUE || s->bss_mode!=MLAN_BSS_MODE_INFRA || s->port_open!=MTRUE ||
        orchard_tsf_owner(a,&generation)!=t || !generation || t->generation!=generation) return 0;
    const BSSDescriptor_t *b=&s->curr_bss_params.bss_descriptor;
    if (!b->channel || b->channel>255 || (b->mac_address[0]&1) || (s->curr_addr[0]&1) ||
        !__builtin_memcmp(b->mac_address,zero,6) || !__builtin_memcmp(s->curr_addr,zero,6) ||
        !__builtin_memcmp(s->curr_addr,b->mac_address,6)) return 0;
    if (first) {
        t->channel=(t_u8)b->channel;
        __builtin_memcpy(t->ap,b->mac_address,6);
        __builtin_memcpy(t->local,s->curr_addr,6);
        __builtin_memcpy(t->country,a->country_code,3);
        return 1;
    }
    return t->channel==b->channel && !__builtin_memcmp(t->ap,b->mac_address,6) &&
        !__builtin_memcmp(t->local,s->curr_addr,6) && !__builtin_memcmp(t->country,a->country_code,3);
}

/* GET_TSF has no echoed action. Check command type, association, full tag,
 * actual request, both PCIe lengths, zero sent payload and non-sentinel result. */
static inline int orchard_tsf_reply(mlan_private *s,const HostCmd_DS_COMMAND *reply,
                                    const mlan_ioctl_req *r)
{
    t_u32 generation=0;
    mlan_adapter *a=s ? s->adapter : MNULL;
    orchard_tsf_trial *t=orchard_tsf_owner(a,&generation);
    if (!t) return 0;
    const t_u32 phase=orchard_tsf_phase(t);
    if ((phase!=ORCHARD_TSF_FIRST && phase!=ORCHARD_TSF_SECOND) ||
        s!=a->priv[0] || generation!=t->generation || !orchard_tsf_link(a,t,0)) return 0;
    const unsigned index=phase==ORCHARD_TSF_SECOND;
    const orchard_tsf_io *io=&t->io[index];
    if (r!=&io->request || !orchard_tsf_valid(io,index) || r->data_read_written ||
        io->data.param.misc_tsf) return 0;
    const t_u8 *sent=orchard_command_envelope(s,reply,r,HostCmd_CMD_GET_TSF,
                                               S_DS_GEN+sizeof(HostCmd_DS_TSF));
    if (!sent) return 0;
    for (unsigned i=0;i<sizeof(HostCmd_DS_TSF);++i) if (sent[i]) return 0;
    const t_u64 stamp=wlan_le64_to_cpu(reply->params.tsf.tsf);
    return stamp && stamp!=~(t_u64)0;
}
