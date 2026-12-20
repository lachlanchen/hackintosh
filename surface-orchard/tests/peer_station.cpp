// SPDX-License-Identifier: GPL-2.0-only
#include <cassert>
#include <cstdio>
#include <cstring>
#include <strings.h>
extern "C" {
#include "mlan.h"
mlan_status mlan_ioctl(void *,mlan_ioctl_req *) { return MLAN_STATUS_PENDING; }
}
using thread_call_t=unsigned *;
static void thread_call_enter(thread_call_t p) { ++*p; }
#include "StationAddress.inc"
#include "PeerStation.hpp"

int main()
{
    using Proof=OrchardStationProof;
    const t_u8 address[6]={2,9,8,7,6,5};
    const t_u8 zero[6]={};
    t_u8 out[6]={};
    StationAddress empty{};
    assert(orchard_station_snapshot(empty,out)==Proof::unchanged);
    empty.getRequest.req_id=MLAN_IOCTL_BSS;
    assert(orchard_station_snapshot(empty,out)==Proof::reject);
    for (unsigned fault=0;fault<15;++fault) {
        StationAddress s{};
        memcpy(s.expected,address,6);
        if (fault==1) s.expected[0]|=1;
        unsigned kicks=0;
        s.issue(nullptr,&kicks,true);
        for (unsigned read=0;read<=1;++read) {
            auto &req=read ? s.getRequest : s.setRequest;
            auto &data=read ? s.getData : s.setData;
            assert(kicks==read+1);
            req.data_read_written=MLAN_SUB_COMMAND_SIZE+MLAN_MAC_ADDR_LENGTH;
            if (read) memcpy(&data.param.mac_addr,s.expected,6);
            assert(orchard_station_snapshot(s,out)==Proof::reject);
            assert(s.complete(&req,MLAN_STATUS_SUCCESS));
            assert(orchard_station_snapshot(s,out)==Proof::reject);
            assert(s.poll(nullptr,&kicks)==(read ? 0 : -1));
        }
        assert(s.state()==StationAddress::idle && kicks==2);
        switch (fault) {
        case 2: s.setRequest.buf_len_needed=1; break;
        case 3: s.getRequest.buf_len_needed=1; break;
        case 4: --s.setRequest.buf_len; break;
        case 5: ++s.getRequest.data_read_written; break;
        case 6: s.getRequest.pbuf=s.setRequest.pbuf; break;
        case 7: s.getRequest.bss_index=1; break;
        case 8: s.setRequest.status_code=1; break;
        case 9: s.setRequest.action=MLAN_ACT_GET; break;
        case 10: s.setData.sub_command=MLAN_OID_BSS_START; break;
        case 11: memset(&s.getData.param.mac_addr,0,6); break;
        case 12: memset(&s.setData.param.mac_addr,0,6); break;
        case 13: memset(s.expected,0,6); break;
        case 14: s.phase=StationAddress::failed; break;
        }
        memset(out,0,6);
        assert(orchard_station_snapshot(s,out)==(fault ? Proof::reject : Proof::confirmed));
        memset(s.expected,0,6);
        assert(!memcmp(out,fault ? zero : address,6));
    }
    std::puts("Peer station: unused and verified address, incomplete states and 14 negative handoffs.");
}
