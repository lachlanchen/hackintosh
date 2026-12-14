// SPDX-License-Identifier: GPL-2.0-only
// Exercise the vendor station entry down to, but not including, its transport.
#include <assert.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"

static mlan_ioctl_req *expected;
static BSSDescriptor_t *selected;
static unsigned accepted;
#ifdef ORCHARD_PERSONAL
static void checkCommand(mlan_private *,BSSDescriptor_t *);
#endif

static mlan_status capture_start(mlan_private *priv,t_void *request,BSSDescriptor_t *row) {
    assert(priv && priv->adapter->priv[0]==priv && request==expected && selected==row);
#ifdef ORCHARD_PERSONAL
    checkCommand(priv,row);
#endif
    ++accepted;
    return MLAN_STATUS_SUCCESS;
}

#define wlan_associate capture_start
#include "mlan_sta_ioctl.c"
#undef wlan_associate

#ifdef ORCHARD_PERSONAL
#include "native_association.inc"
#endif

void startCandidate(void *adapter,mlan_ioctl_req *req) {
    mlan_adapter *a=adapter;
    mlan_private *p=a->priv[0];
    assert(req && req->action==MLAN_ACT_SET && req->req_id==MLAN_IOCTL_BSS && !req->bss_index);
    mlan_ds_bss *bss=(mlan_ds_bss *)req->pbuf;
    assert(bss->sub_command==MLAN_OID_BSS_START);
    mlan_ssid_bssid *wanted=&bss->param.ssid_bssid;
    assert(wanted->idx && wanted->idx<=a->num_in_scan_table);
    selected=&a->pscan_table[wanted->idx-1];
    expected=req;
    p->port_ctrl_mode=MTRUE;
    p->port_open=MTRUE;
    accepted=0;
#define REFUSE(field,value) do { \
    __typeof__(field) original=(field); (field)=(value); \
    assert(wlan_bss_ioctl_start(a,req)==MLAN_STATUS_FAILURE); \
    assert(!accepted && p->port_open && req->status_code==MLAN_ERROR_INVALID_PARAMETER); \
    req->status_code=0; (field)=original; \
} while (0)
    REFUSE(selected->mac_address[5],selected->mac_address[5]^1);
    REFUSE(selected->ssid.ssid[0],selected->ssid.ssid[0]^1);
    REFUSE(selected->ssid.ssid_len,0);
    REFUSE(selected->channel,149);
#ifdef ORCHARD_CHANNEL
    REFUSE(selected->phy_param_set.ds_param_set.current_chan,0);
    REFUSE(selected->phy_param_set.ds_param_set.current_chan,149);
    REFUSE(selected->phy_param_set.ds_param_set.len,2);
    REFUSE(selected->phy_param_set.ds_param_set.element_id,FH_PARAM_SET);
#endif
    REFUSE(selected->bss_band,0);
    REFUSE(selected->bss_mode,MLAN_BSS_MODE_IBSS);
    REFUSE(p->bss_mode,MLAN_BSS_MODE_IBSS);
    REFUSE(a->num_in_scan_table,wanted->idx-1);
    REFUSE(a->num_in_scan_table,MRVDRV_MAX_BSSID_LIST+1);
    REFUSE(a->pscan_table,MNULL);
    REFUSE(wanted->idx,0);
    REFUSE(wanted->ssid.ssid_len,33);
#ifdef ORCHARD_PERSONAL
    REFUSE(p->wps.session_enable,MTRUE);
    REFUSE(p->sec_info.wpa_enabled,MTRUE);
    REFUSE(p->sec_info.ewpa_enabled,!p->sec_info.ewpa_enabled);
    REFUSE(p->sec_info.wpa2_enabled,!p->sec_info.wpa2_enabled);
    REFUSE(p->sec_info.encryption_mode,MLAN_ENCRYPTION_MODE_TKIP);
    if (selected->prsn_ie) {
        REFUSE(selected->prsn_ie,MNULL);
        REFUSE(p->wpa_ie_len,0);
        for (unsigned i=0;i<p->wpa_ie_len;++i) REFUSE(p->wpa_ie[i],p->wpa_ie[i]^1);
    }
#endif
#undef REFUSE
    assert(wlan_bss_ioctl_start(a,req)==MLAN_STATUS_PENDING && accepted==1 && !p->port_open);
#ifndef ORCHARD_RELEASE
    p->port_ctrl_mode=MFALSE;
#endif
    expected=MNULL;
    selected=MNULL;
}
