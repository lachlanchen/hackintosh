// SPDX-License-Identifier: GPL-2.0-only
#pragma once
/* Offline MLAN experiment only. A second firmware BSS is not an AWDL
 * interface. No peer address, activation command or traffic is requested. */
#if !defined(WIFI_DIRECT_SUPPORT) || !defined(ORCHARD_PEER_FIXTURE)
#error "Dual BSS setup is restricted to the peer fixture"
#endif

static inline mlan_status orchard_pair_profile(t_u32 card,mlan_status status,
                                              const mlan_hw_info *hw,mlan_bss_tbl *table)
{
    /* Same legacy WLAN band mask as NXP's Linux hardware-spec callback.
     * This does not establish concurrent operation or peer MAC support. */
    const t_u32 bands=(1u<<8)|(1u<<9)|(1u<<10);
    if (status!=MLAN_STATUS_SUCCESS || card!=CARD_TYPE_PCIE8897 || !hw ||
        !(hw->fw_cap&bands) || hw->fw_cap==~(t_u32)0 || !table || MLAN_MAX_BSS_NUM<2)
        return MLAN_STATUS_FAILURE;
    /* Reject a replay, sparse slots and truncated attributes before making
     * the single change. Firmware numbers are per type, not per host slot. */
    for (unsigned i=0;i<MLAN_MAX_BSS_NUM;++i) {
        const mlan_bss_attr *p=&table->bss_attr[i];
        if (p->active!=(i==0) || p->bss_num || p->bss_virtual || p->bss_priority ||
            p->frame_type!=MLAN_DATA_FRAME_TYPE_ETH_II || p->bss_type!=MLAN_BSS_TYPE_STA)
            return MLAN_STATUS_FAILURE;
    }
    table->bss_attr[1].bss_type=MLAN_BSS_TYPE_WIFIDIRECT;
    table->bss_attr[1].active=MTRUE;
    return MLAN_STATUS_SUCCESS;
}
