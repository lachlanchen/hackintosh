// SPDX-License-Identifier: GPL-2.0-only
// The 8897 response format is documented in wlan_ret_802_11_associate.
// Record only a reason and bounded status after the request is returned.
// In particular, never publish the response buffer, capabilities or AID.
struct StationAssociation {
    enum Reason : t_u32 {
        unknown=0, internalAssociation, unhandledAuthentication, refusedAuthentication,
        associationTimeout, authenticationTimeout, internalAuthentication, rejected, count
    };
    t_u32 values[count],last;
    t_u16 reported;
    bool duplicate;

    // Serialized by connectLock, including the disconnect-before-ioctl case.
    void begin() { reported=0; duplicate=false; }
    void logger(const mlan_event &event) {
        if (reported || event.bss_index || event.event_len!=2) { duplicate=true; return; }
        reported=word(event.event_buf);
        if (!reported) duplicate=true;
    }
    static t_u16 word(const t_u8 *bytes) {
        return t_u16(bytes[0]) | (t_u16(bytes[1])<<8);
    }
    Reason classify(const t_u8 *bytes,t_u32 length) const {
        if (!bytes || length<6 || length>ASSOC_RSP_BUF_SIZE || duplicate ||
            !reported || reported>255 || word(bytes+2)!=reported) return unknown;
        const t_u16 cap=word(bytes);
        if (word(bytes+4)!=0xffff) {
            // An encapsulated management header is not a bare association reply.
            if (length>=30 && ((cap&0xff)==0x10 || (cap&0xff)==0x30)) return unknown;
            return cap>=0xfffb ? unknown : rejected;
        }
        switch (cap) {
            case 0xffff: return internalAssociation;
            case 0xfffe: return unhandledAuthentication;
            case 0xfffd: return refusedAuthentication;
            case 0xfffc: return reported==1 ? associationTimeout :
                                reported==2 ? authenticationTimeout : unknown;
            case 0xfffb: return internalAuthentication;
            default: return unknown;
        }
    }
    void failed(const mlan_ds_bss &bss) {
        const auto &reply=bss.param.ssid_bssid.assoc_rsp;
        const auto why=bss.sub_command==MLAN_OID_BSS_START ?
            classify(reply.assoc_resp_buf,reply.assoc_resp_len) : unknown;
        __atomic_fetch_add(&values[why],1U,__ATOMIC_RELAXED);
        __atomic_store_n(&last,why ? (t_u32(why)<<16)|reported : 0,__ATOMIC_RELEASE);
    }
    void snapshot(t_u32 (&out)[count+2]) const {
        out[0]=1;
        out[1]=__atomic_load_n(&last,__ATOMIC_ACQUIRE);
        for (unsigned i=0;i<count;++i) out[i+2]=__atomic_load_n(&values[i],__ATOMIC_RELAXED);
    }
};
