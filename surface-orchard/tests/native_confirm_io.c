// SPDX-License-Identifier: GPL-2.0-only
// Supply the driver's actual request and decoded BSS table to NXP's
// station lookup. Do not invoke BSS_START or any command transport.
#include "native_scan_io.c"

#ifdef ORCHARD_RECOVERY
void verifySelectedScan(mlan_ioctl_req *request,const t_u8 *peer,unsigned channel) {
    assert(request && request->req_id==MLAN_IOCTL_SCAN && request->action==MLAN_ACT_SET);
    mlan_ds_scan *scan=(mlan_ds_scan *)request->pbuf;
    assert(scan && scan->sub_command==MLAN_OID_SCAN_USER_CONFIG);
    assert(request->buf_len>=sizeof(wlan_user_scan_cfg)+
           __builtin_offsetof(mlan_ds_scan,param.user_scan.scan_cfg_buf));
    wlan_user_scan_cfg *cfg=(wlan_user_scan_cfg *)scan->param.user_scan.scan_cfg_buf;
    assert(scan->param.user_scan.scan_cfg_len==sizeof(*cfg) && !cfg->keep_previous_scan);
    for (unsigned i=0;i<sizeof(cfg->ssid_list);++i) assert(!((const t_u8 *)cfg->ssid_list)[i]);
    assert(!__builtin_memcmp(cfg->specific_bssid,peer,6) && !cfg->chan_list[1].chan_number);
    station.bss_mode=MLAN_BSS_MODE_INFRA;
    station.config_bands=adapter.fw_bands=BAND_B|BAND_G|BAND_A;
    wlan_scan_cmd_config_tlv output={0};
    ChanScanParamSet_t entries[WLAN_USER_SCAN_CHAN_MAX]={0};
    MrvlIEtypes_ChanListParamSet_t *last=MNULL;
    t_u8 maximum=0,filtered=0,current=0;
    assert(wlan_scan_setup_scan_config(&station,cfg,&output.config,&last,entries,
                                       &maximum,&filtered,&current)==MLAN_STATUS_SUCCESS);
    assert(maximum && filtered && !cfg->ssid_filter && !__builtin_memcmp(output.config.specific_bssid,peer,6));
    assert(entries[0].chan_number==channel && entries[0].bandcfg.chanBand==(channel>14));
    assert(entries[0].chan_scan_mode.passive_scan && !entries[0].chan_scan_mode.passive_to_active_scan);
    assert(entries[0].min_scan_time==230 && entries[0].max_scan_time==230 && !entries[1].chan_number);
}
#endif

#ifdef ORCHARD_CHANNEL
int metadataChannel(unsigned ch,int five) {
    BSSDescriptor_t bss={0};
    const t_u16 band=five ? BAND_A : BAND_G;
    bss.bss_band=band;
    orchard_scan_channel(&bss,band,(t_u8)ch);
    const int valid=orchard_station_channel(&bss);
    IEEEtypes_DsParamSet_t *ds=&bss.phy_param_set.ds_param_set;
    assert(bss.channel==ch && !ds->len && !ds->element_id && !bss.pbeacon_buf);
    if (!valid) return 0;
    ds->element_id=DS_PARAM_SET;
    assert(!orchard_station_channel(&bss));
    ds->len=1;
    orchard_scan_channel(&bss,band,(t_u8)ch);
    assert(orchard_station_channel(&bss));
    orchard_scan_channel(&bss,band,(t_u8)(ch+1));
    assert(!orchard_station_channel(&bss) && ds->current_chan==ch);
    bss.channel=ch+256;
    assert(!orchard_station_channel(&bss));
    bss.channel=0;
    ds->element_id=FH_PARAM_SET;
    orchard_scan_channel(&bss,band,(t_u8)ch);
    assert(!orchard_station_channel(&bss));
    return 1;
}
#endif

// Compile the same feature paths as the native host, without a log sink.
#ifndef ORCHARD_RELEASE
t_u32 mlan_drvdbg=0;
__typeof__(print_callback) print_callback=MNULL;
#endif
#ifdef ORCHARD_PERSONAL
// Keep the indirect call in C for Clang's function sanitizer, then call
// the C++ driver's native unaligned reader through a direct C interface.
extern t_u16 testRead16(const void *);
static t_u16 word(const void *p) { return testRead16(p); }
#endif

void findCandidate(mlan_ioctl_req *request,int secure) {
    assert(request && request->req_id==MLAN_IOCTL_BSS && request->action==MLAN_ACT_GET);
    mlan_ds_bss *bss=(mlan_ds_bss *)request->pbuf;
    assert(bss && bss->sub_command==MLAN_OID_BSS_FIND_BSS);
    assert(!bss->param.ssid_bssid.idx && !bss->param.ssid_bssid.channel);
    station.bss_mode=MLAN_BSS_MODE_INFRA;
    station.config_bands=adapter.config_bands=BAND_G|BAND_B|BAND_A;
    // wlan_init_priv sets this explicitly; a zeroed station is not enough.
    station.sec_info.wep_status=Wlan802_11WEPDisabled;
#ifdef ORCHARD_PERSONAL
    adapter.callbacks.moal_unaligned_access.moal_read_u16=word;
    assert(station.sec_info.authentication_mode==MLAN_AUTH_MODE_OPEN);
    assert(station.sec_info.encryption_mode==(secure ? MLAN_ENCRYPTION_MODE_CCMP : MLAN_ENCRYPTION_MODE_NONE));
    assert(station.sec_info.ewpa_enabled==secure);
    assert(station.sec_info.wpa2_enabled==secure && !station.sec_info.wpa_enabled);
#else
    station.sec_info.authentication_mode=MLAN_AUTH_MODE_OPEN;
    station.sec_info.encryption_mode=secure ? MLAN_ENCRYPTION_MODE_CCMP : MLAN_ENCRYPTION_MODE_NONE;
    station.sec_info.ewpa_enabled=secure;
#endif
    assert(!station.media_connected && !station.wps.session_enable);
#ifdef ORCHARD_RELEASE
    extern void stationFind(mlan_private *,mlan_ioctl_req *,int);
    stationFind(&station,request,secure);
#else
    assert(wlan_find_bss(&station,request)==MLAN_STATUS_SUCCESS);
#endif
}
