// SPDX-License-Identifier: GPL-2.0-only
// The driver owns one physical STA. The firmware owns each submitted buffer
// until completion, including after the Wi-Fi command has timed out.
struct StationAddress {
    enum Phase : unsigned { idle, setting, written, reading, verified, failed };
    unsigned phase;
    t_u8 expected[MLAN_MAC_ADDR_LENGTH];
    mlan_ioctl_req setRequest, getRequest;
    mlan_ds_bss setData, getData;

    unsigned state() const { return __atomic_load_n(&phase,__ATOMIC_ACQUIRE); }

    bool matches(bool write) const {
        const auto &req=write ? setRequest : getRequest;
        const auto &data=write ? setData : getData;
        return req.req_id==MLAN_IOCTL_BSS && !req.bss_index && !req.status_code &&
            req.action==(write ? MLAN_ACT_SET : MLAN_ACT_GET) &&
            req.pbuf==reinterpret_cast<const t_u8 *>(&data) && req.buf_len==sizeof(data) &&
            req.data_read_written==MLAN_SUB_COMMAND_SIZE+MLAN_MAC_ADDR_LENGTH &&
            data.sub_command==MLAN_OID_BSS_MAC_ADDR &&
            !memcmp(&data.param.mac_addr,expected,sizeof(expected));
    }

    bool complete(mlan_ioctl_req *req,mlan_status status) {
        const bool write=req==&setRequest;
        if (!write && req!=&getRequest) return false;
        unsigned from=write ? setting : reading;
        if (state()!=from) return true;
        unsigned to=status==MLAN_STATUS_SUCCESS && matches(write) ?
            (write ? written : verified) : failed;
        __atomic_compare_exchange_n(&phase,&from,to,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
        return true;
    }

    void issue(void *adapter,thread_call_t mainCall,bool write) {
        auto &req=write ? setRequest : getRequest;
        auto &data=write ? setData : getData;
        bzero(&req,sizeof(req));
        bzero(&data,sizeof(data));
        req.req_id=MLAN_IOCTL_BSS;
        req.action=write ? MLAN_ACT_SET : MLAN_ACT_GET;
        req.buf_len=sizeof(data);
        req.pbuf=reinterpret_cast<t_u8 *>(&data);
        data.sub_command=MLAN_OID_BSS_MAC_ADDR;
        if (write) memcpy(&data.param.mac_addr,expected,sizeof(expected));
        __atomic_store_n(&phase,write ? setting : reading,__ATOMIC_RELEASE);
        auto status=mlan_ioctl(adapter,&req);
        if (status==MLAN_STATUS_PENDING) thread_call_enter(mainCall);
        else complete(&req,status);
    }

    int poll(void *adapter,thread_call_t mainCall) {
        switch (state()) {
        case setting:
        case reading: return -1;
        case written: issue(adapter,mainCall,false); return -1;
        case verified:
            __atomic_store_n(&phase,idle,__ATOMIC_RELEASE);
            return 0;
        default: return -2; // Never reuse a failed or indeterminate transaction.
        }
    }
};
