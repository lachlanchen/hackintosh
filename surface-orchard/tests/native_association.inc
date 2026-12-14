// SPDX-License-Identifier: GPL-2.0-only
// In-memory association only. No command queue, hardware or workspace keys.
#ifdef ORCHARD_RELEASE
#include "native_key.inc"
#endif
mlan_status wlan_prepare_cmd(pmlan_private priv,t_u16 command,t_u16 action,
                             t_u32 oid,t_void *request,t_void *data) {
#ifdef ORCHARD_RELEASE
    if (key.expected) return keyCommand(priv,command,action,oid,request,data);
#endif
    (void)priv; (void)command; (void)action; (void)oid; (void)request; (void)data;
    assert(0 && "unexpected transport request");
    return MLAN_STATUS_FAILURE;
}

static t_u8 scratch[WLAN_SUPPORTED_RATES];
static t_u8 outstanding;
static mlan_status rate_alloc(t_void *handle,t_u32 n,t_u32 flags,t_u8 **out) {
    assert(handle && flags && n && n<=sizeof(scratch) && !outstanding);
    *out=scratch;
    outstanding=1;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status rate_free(t_void *handle,t_u8 *buf) {
    assert(handle && buf==scratch && outstanding);
    outstanding=0;
    return MLAN_STATUS_SUCCESS;
}

void checkCompanion(void *adapter,unsigned row,int companion) {
    mlan_adapter *a=adapter;
    assert(row && row<=a->num_in_scan_table);
    assert((a->pscan_table[row-1].pwpa_ie!=MNULL)==companion);
}

void applyPersonal(void *adapter,mlan_ioctl_req *req,unsigned phase) {
    assert(req->action==MLAN_ACT_SET && !req->bss_index);
    mlan_status rc=MLAN_STATUS_FAILURE;
    switch (phase) {
    case 2: case 7: rc=wlan_misc_ioctl_gen_ie(adapter,req); break;
    case 3: rc=wlan_sec_ioctl_auth_mode(adapter,req); break;
    case 4: rc=wlan_sec_ioctl_encrypt_mode(adapter,req); break;
    case 5: {
        // No radio access. The full fixture exercises the command in memory.
        mlan_ds_sec_cfg *sec=(mlan_ds_sec_cfg *)req->pbuf;
        assert(sec->sub_command==MLAN_OID_SEC_CFG_PASSPHRASE);
        assert(sec->param.passphrase.psk_type==MLAN_PSK_PMK);
#ifdef ORCHARD_RELEASE
        if (key.station) stationKey(adapter,req);
#endif
        return;
    }
    case 6: rc=wlan_sec_ioctl_ewpa_enable(adapter,req); break;
    }
    assert(rc==MLAN_STATUS_SUCCESS);
}

static void checkCommand(mlan_private *p,BSSDescriptor_t *bss) {
    static const mlan_card_info info={0};
    p->adapter->pcard_info=&info;
    p->adapter->callbacks.moal_malloc=rate_alloc;
    p->adapter->callbacks.moal_mfree=rate_free;
    p->is_data_rate_auto=MTRUE;
    p->pattempted_bss_desc=MNULL;
    union { HostCmd_DS_COMMAND cmd; t_u8 bytes[4096]; } buffer={0};
    const int secure=bss->cap_info.privacy;
    // Invalidating the explicit RSN selection between START and the
    // command must not fall through into the EWPA auto-selection path.
    p->sec_info.wpa2_enabled=!secure;
    assert(wlan_cmd_802_11_associate(p,&buffer.cmd,bss)==MLAN_STATUS_FAILURE);
    assert(!buffer.cmd.command && !p->pattempted_bss_desc);
    p->sec_info.wpa2_enabled=secure;
#ifdef ORCHARD_CHANNEL
    t_u8 original=bss->phy_param_set.ds_param_set.current_chan;
    bss->phy_param_set.ds_param_set.current_chan=0;
    assert(wlan_cmd_802_11_associate(p,&buffer.cmd,bss)==MLAN_STATUS_FAILURE);
    assert(!buffer.cmd.command && !p->pattempted_bss_desc);
    bss->phy_param_set.ds_param_set.current_chan=original;
#endif
    assert(wlan_cmd_802_11_associate(p,&buffer.cmd,bss)==MLAN_STATUS_SUCCESS);
    assert(!outstanding && p->pattempted_bss_desc==bss && buffer.cmd.command==HostCmd_CMD_802_11_ASSOCIATE);
    unsigned n=buffer.cmd.size, pos=S_DS_GEN+sizeof(HostCmd_DS_802_11_ASSOCIATE);
    assert(pos<n && n<=sizeof(buffer.bytes));
    unsigned rsns=0,channels=0;
    while (pos<n) {
        assert(n-pos>=4);
        const t_u8 *q=buffer.bytes+pos;
        const unsigned type=q[0]+256U*q[1], size=q[2]+256U*q[3];
        pos+=4;
        assert(size<=n-pos && type!=WPA_IE);
        if (type==TLV_TYPE_PHY_DS) {
            assert(size==1 && q[4]==bss->channel);
            ++channels;
        }
        if (type==RSN_IE) {
            assert(secure && size==20 && !__builtin_memcmp(q+4,p->wpa_ie+2,size));
            ++rsns;
        }
        pos+=size;
    }
    assert(rsns==(unsigned)secure && channels==1);
#ifndef ORCHARD_RELEASE
    p->pattempted_bss_desc=MNULL;
#endif
}
