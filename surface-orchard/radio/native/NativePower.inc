// SPDX-License-Identifier: GPL-2.0-only
// SET can be a cache hit in wlan_radio_ioctl_radio_ctl. Only a new GET can
// confirm the radio value. The station initiates and polls under fFirmwareLock;
// MLAN owns each buffer until the corresponding completion publishes its result.
struct RadioPower {
    enum Phase : unsigned { idle, setting, setDone, reading, readDone, failed };
    unsigned phase;
    unsigned expected;
    mlan_ioctl_req setRequest, readRequest;
    mlan_ds_radio_cfg setData, readData;

    unsigned state() const { return __atomic_load_n(&phase,__ATOMIC_ACQUIRE); }

    bool complete(mlan_ioctl_req *req, mlan_status status) {
        const bool write=req==&setRequest;
        if (!write && req!=&readRequest) return false;
        unsigned from=write ? setting : reading;
        unsigned to=status==MLAN_STATUS_SUCCESS ? (write ? setDone : readDone) : failed;
        // A duplicate SET completion cannot finish a pending GET.
        __atomic_compare_exchange_n(&phase,&from,to,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
        return true;
    }

    void issue(void *adapter, thread_call_t mainCall, bool write) {
        auto &req=write ? setRequest : readRequest;
        auto &data=write ? setData : readData;
        bzero(&req,sizeof(req));
        bzero(&data,sizeof(data));
        req.action=write ? MLAN_ACT_SET : MLAN_ACT_GET;
        req.req_id=MLAN_IOCTL_RADIO_CFG;
        req.pbuf=reinterpret_cast<t_u8 *>(&data);
        req.buf_len=sizeof(data);
        data.sub_command=MLAN_OID_RADIO_CTRL;
        if (write) data.param.radio_on_off=expected;
        __atomic_store_n(&phase,write ? setting : reading,__ATOMIC_RELEASE);
        auto status=mlan_ioctl(adapter,&req);
        if (status==MLAN_STATUS_PENDING) thread_call_enter(mainCall);
        else complete(&req,status);
    }

    bool matches(bool write) const {
        const auto &req=write ? setRequest : readRequest;
        const auto &data=write ? setData : readData;
        return req.req_id==MLAN_IOCTL_RADIO_CFG && req.action==(write ? MLAN_ACT_SET : MLAN_ACT_GET) &&
            !req.bss_index && !req.status_code && req.buf_len==sizeof(data) &&
            req.pbuf==reinterpret_cast<const t_u8 *>(&data) &&
            (req.data_read_written==sizeof(data) || (write && !req.data_read_written)) &&
            data.sub_command==MLAN_OID_RADIO_CTRL && data.param.radio_on_off==expected;
    }

    int poll(void *adapter, thread_call_t mainCall) {
        const unsigned p=state();
        if (p==setting || p==reading) return -1;
        if (p==setDone && matches(true)) {
            issue(adapter,mainCall,false);
            return -1;
        }
        const int result=p==readDone && matches(false) ? int(expected) : -2;
        __atomic_store_n(&phase,idle,__ATOMIC_RELEASE);
        return result;
    }
};
