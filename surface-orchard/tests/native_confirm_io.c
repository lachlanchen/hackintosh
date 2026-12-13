// SPDX-License-Identifier: GPL-2.0-only
// Supply the driver's actual request and decoded BSS table to NXP's
// station lookup. Do not invoke BSS_START or any command transport.
#include "native_scan_io.c"

// Compile the same feature paths as the native host, without a log sink.
t_u32 mlan_drvdbg=0;
__typeof__(print_callback) print_callback=MNULL;

void findCandidate(mlan_ioctl_req *request,int secure) {
    assert(request && request->req_id==MLAN_IOCTL_BSS && request->action==MLAN_ACT_GET);
    mlan_ds_bss *bss=(mlan_ds_bss *)request->pbuf;
    assert(bss && bss->sub_command==MLAN_OID_BSS_FIND_BSS);
    assert(!bss->param.ssid_bssid.idx && !bss->param.ssid_bssid.channel);
    station.bss_mode=MLAN_BSS_MODE_INFRA;
    station.config_bands=adapter.config_bands=BAND_G|BAND_B|BAND_A;
    // wlan_init_priv sets this explicitly; a zeroed station is not enough.
    station.sec_info.wep_status=Wlan802_11WEPDisabled;
    station.sec_info.authentication_mode=MLAN_AUTH_MODE_OPEN;
    station.sec_info.encryption_mode=secure ? MLAN_ENCRYPTION_MODE_CCMP : MLAN_ENCRYPTION_MODE_NONE;
    station.sec_info.ewpa_enabled=secure;
    assert(!station.media_connected && !station.wps.session_enable);
    assert(wlan_find_bss(&station,request)==MLAN_STATUS_SUCCESS);
}
