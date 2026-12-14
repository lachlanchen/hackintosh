// SPDX-License-Identifier: GPL-2.0-only
// In-memory PMK setup for the full handoff fixture. Never issue a command.
// Only the generated request from the station fixture can enter this path.
enum { keyHeader=S_DS_GEN+sizeof(HostCmd_DS_802_11_SUPPLICANT_PMK)-1,
       keyBytes=sizeof(MrvlIEtypesHeader_t)+MLAN_MAX_KEY_LENGTH };
static struct {
    mlan_private *station;
    mlan_ioctl_req *expected;
    unsigned sets,queries;
    HostCmd_DS_COMMAND set;
} key;

static mlan_status keyCommand(mlan_private *p,t_u16 command,t_u16 action,t_u32 oid,
                              void *request,void *data) {
    assert(p && key.station==p && request && request==key.expected && !oid);
    assert(command==HostCmd_CMD_SUPPLICANT_PMK && data && !key.queries);
    assert(IS_FW_SUPPORT_SUPPLICANT(p->adapter));
    const mlan_ds_passphrase *pass=&((mlan_ds_sec_cfg *)data)->param.passphrase;
    HostCmd_DS_COMMAND wire={0};
    assert(wlan_ops_sta_prepare_cmd(p,command,action,oid,request,data,&wire)==MLAN_STATUS_SUCCESS);
    assert(wire.command==command && !wire.result && wire.size<=sizeof(wire));
    assert(wire.params.esupplicant_psk.action==action && !wire.params.esupplicant_psk.cache_result);
    const t_u8 *raw=(const t_u8 *)&wire;
    unsigned at=keyHeader;
    if (action==HostCmd_ACT_GEN_SET) {
        assert(!key.sets && pass->psk_type==MLAN_PSK_PMK && data==key.expected->pbuf);
        assert(wire.size>=at+keyBytes && raw[at]+256U*raw[at+1]==TLV_TYPE_PMK);
        assert(raw[at+2]==MLAN_MAX_KEY_LENGTH && !raw[at+3]);
        assert(!__builtin_memcmp(raw+at+4,pass->psk.pmk.pmk,MLAN_MAX_KEY_LENGTH));
        key.set=wire;
        ++key.sets;
        at+=keyBytes;
    } else {
        assert(action==HostCmd_ACT_GEN_GET && pass->psk_type==MLAN_PSK_QUERY);
        if (key.sets) {
            assert(key.sets==1 && wire.size>=at && wire.size+keyBytes==key.set.size);
            assert(!__builtin_memcmp(raw+at,(const t_u8 *)&key.set+at+keyBytes,wire.size-at));
        } else assert(p->ewpa_query && !p->sec_info.ewpa_enabled);
        ++key.queries;
    }
    assert(pass->ssid.ssid_len && pass->ssid.ssid_len<=MLAN_MAX_SSID_LENGTH);
    assert(wire.size==at+4+pass->ssid.ssid_len && raw[at]+256U*raw[at+1]==TLV_TYPE_SSID);
    assert(raw[at+2]==pass->ssid.ssid_len && !raw[at+3]);
    assert(!__builtin_memcmp(raw+at+4,pass->ssid.ssid,pass->ssid.ssid_len));
    key.expected=NULL;
    return MLAN_STATUS_SUCCESS;
}

static void stationKey(mlan_adapter *a,mlan_ioctl_req *req) {
    mlan_private *p=a->priv[0];
    const t_u8 warm=p->ewpa_query;
    assert(key.station==p && !key.sets && !key.queries);
    if (!IS_FW_SUPPORT_SUPPLICANT(a)) {
        // MLAN reports immediate success without preparing a command.
        assert(!warm && wlan_sec_ioctl_passphrase(a,req)==MLAN_STATUS_SUCCESS);
        assert(!key.sets && !p->ewpa_query);
        a->fw_cap_info|=FW_CAPINFO_SUPPLICANT_SUPPORT;
    }
    key.expected=req;
    assert(wlan_sec_ioctl_passphrase(a,req)==MLAN_STATUS_PENDING);
    assert(!key.expected && key.sets==1 && p->ewpa_query==warm);
    HostCmd_DS_COMMAND reply={0};
    reply.command=HostCmd_CMD_SUPPLICANT_PMK|HostCmd_RET_BIT;
    reply.size=keyHeader;
    reply.params.esupplicant_psk.action=HostCmd_ACT_GEN_SET;
    assert(wlan_ret_802_11_supplicant_pmk(p,&reply,req)==MLAN_STATUS_SUCCESS);
    assert(p->ewpa_query && !req->status_code);
}

// A table match without cached material must not reach association.
// Use an independent request: the success case below still needs its
// original lookup inputs, not fields filled in by this reply.
static void checkEmptyReply(mlan_private *p,const mlan_ioctl_req *req) {
    mlan_ioctl_req copy=*req;
    mlan_ds_bss bss=*(const mlan_ds_bss *)req->pbuf;
    copy.pbuf=(t_u8 *)&bss;
    HostCmd_DS_COMMAND empty={0};
    empty.command=HostCmd_CMD_SUPPLICANT_PMK|HostCmd_RET_BIT;
    empty.size=keyHeader;
    empty.params.esupplicant_psk.action=HostCmd_ACT_GEN_GET;
    assert(p->sec_info.ewpa_enabled);
    const mlan_status rc=wlan_ret_802_11_supplicant_pmk(p,&empty,&copy);
    assert(!p->sec_info.ewpa_enabled && !p->media_connected);
    if (rc==MLAN_STATUS_SUCCESS) {
        assert(bss.param.ssid_bssid.idx && bss.param.ssid_bssid.idx<=p->adapter->num_in_scan_table);
        copy.action=MLAN_ACT_SET;
        bss.sub_command=MLAN_OID_BSS_START;
        const t_u8 prior=p->port_open;
        BSSDescriptor_t *const before=p->pattempted_bss_desc;
        assert(wlan_bss_ioctl_start(p->adapter,&copy)==MLAN_STATUS_FAILURE);
        assert(copy.status_code==MLAN_ERROR_INVALID_PARAMETER && p->port_open==prior);
        assert(p->pattempted_bss_desc==before);
    } else assert(rc==MLAN_STATUS_FAILURE && copy.status_code==MLAN_ERROR_INVALID_PARAMETER);
}

void stationFind(mlan_private *p,mlan_ioctl_req *req,int secure) {
    if (!key.station || (!secure && !p->ewpa_query)) {
        assert(!p->ewpa_query && !key.sets && !key.queries);
        assert(wlan_bss_ioctl_find_bss(p->adapter,req)==MLAN_STATUS_SUCCESS);
        return;
    }
    assert(key.station==p && key.sets==(unsigned)secure && !key.queries && p->ewpa_query);
    key.expected=req;
    assert(wlan_bss_ioctl_find_bss(p->adapter,req)==MLAN_STATUS_PENDING);
    assert(!key.expected && key.queries==1);
    if (!secure) {
        // After a protected connection ewpa_query stays set. A new
        // explicit open selection still issues GET, but never a SET.
        HostCmd_DS_COMMAND empty={0};
        empty.command=HostCmd_CMD_SUPPLICANT_PMK|HostCmd_RET_BIT;
        empty.size=keyHeader;
        empty.params.esupplicant_psk.action=HostCmd_ACT_GEN_GET;
        assert(wlan_ret_802_11_supplicant_pmk(p,&empty,req)==MLAN_STATUS_SUCCESS);
        assert(!p->sec_info.ewpa_enabled && !p->sec_info.wpa2_enabled && !req->status_code);
        return;
    }
    checkEmptyReply(p,req);
    // Return only the synthetic TLVs remembered by the in-memory SET.
    key.set.command|=HostCmd_RET_BIT;
    key.set.params.esupplicant_psk.action=HostCmd_ACT_GEN_GET;
    assert(wlan_ret_802_11_supplicant_pmk(p,&key.set,req)==MLAN_STATUS_SUCCESS);
    assert(!req->status_code && p->sec_info.ewpa_enabled);
    __builtin_memset(&key.set,0,sizeof(key.set));
}
