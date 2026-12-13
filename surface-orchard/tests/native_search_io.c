// SPDX-License-Identifier: GPL-2.0-only
// In-memory MLAN command builder. No connection to firmware or transport.
#include "native_scan_io.c"

void searchConfig(mlan_ioctl_req *request,const t_u8 *name,unsigned length)
{
    assert(request && request->req_id==MLAN_IOCTL_SCAN && request->action==MLAN_ACT_SET);
    mlan_ds_scan *scan=(mlan_ds_scan *)request->pbuf;
    assert(scan && request->buf_len>=sizeof(wlan_user_scan_cfg)+
           __builtin_offsetof(mlan_ds_scan,param.user_scan.scan_cfg_buf));
    assert(scan->sub_command==MLAN_OID_SCAN_USER_CONFIG &&
           scan->param.user_scan.scan_cfg_len==sizeof(wlan_user_scan_cfg));
    wlan_user_scan_cfg *cfg=(wlan_user_scan_cfg *)scan->param.user_scan.scan_cfg_buf;
    assert(!cfg->scan_cfg_only && !cfg->ssid_filter && !cfg->ssid_list[0].max_len);
    assert(length<=32 && (!length || name));
    for (unsigned i=0;i<sizeof(cfg->ssid_list);++i)
        assert(((const t_u8 *)cfg->ssid_list)[i]==(i<length ? name[i] : 0));

    station.bss_mode=MLAN_BSS_MODE_INFRA;
    station.config_bands=adapter.fw_bands=BAND_B|BAND_G|BAND_A;
    adapter.scan_probes=2;
    adapter.passive_scan_time=110;
    adapter.active_scan_time=42;
    adapter.specific_scan_time=23;
    wlan_scan_cmd_config_tlv output={0};
    ChanScanParamSet_t channels[WLAN_USER_SCAN_CHAN_MAX]={0};
    MrvlIEtypes_ChanListParamSet_t *last=MNULL;
    t_u8 maximum=0,filtered=0,current=0;
    assert(wlan_scan_setup_scan_config(&station,cfg,&output.config,&last,channels,
                                       &maximum,&filtered,&current)==MLAN_STATUS_SUCCESS);
    assert(maximum && !current && output.config.bss_mode==MLAN_SCAN_MODE_BSS);
    assert(filtered==!!length && cfg->ssid_filter==!!length);
    const t_u8 *end=(const t_u8 *)last;
    const t_u8 *p=output.config.tlv_buf;
    assert(p<end && end<=output.config_alloc_buf+sizeof(output.config_alloc_buf));
    unsigned names=0;
    while (p<end) {
        assert(end-p>=4);
        unsigned type=p[0]+256*p[1],n=p[2]+256*p[3];
        p+=4;
        assert(end-p>=n);
        if (type==TLV_TYPE_WILDCARDSSID) {
            assert(length && n==length+1 && p[0]==0);
            assert(!__builtin_memcmp(p+1,name,length));
            ++names;
        }
        p+=n;
    }
    assert(names==!!length);
    for (unsigned i=0;i<WLAN_USER_SCAN_CHAN_MAX;++i) {
        const wlan_user_scan_chan *input=&cfg->chan_list[i];
        assert(channels[i].chan_number==input->chan_number);
        if (!input->chan_number) break;
        assert(channels[i].bandcfg.chanBand==input->radio_type);
        const int passive=input->scan_type==2;
        assert(channels[i].chan_scan_mode.passive_scan==passive);
        assert(!channels[i].chan_scan_mode.passive_to_active_scan);
        assert(!passive || !length);
        unsigned dwell=passive ? 110 : (length ? 23 : 42);
        assert(channels[i].min_scan_time==dwell && channels[i].max_scan_time==dwell);
    }
}
