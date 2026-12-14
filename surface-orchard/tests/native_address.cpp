// SPDX-License-Identifier: GPL-2.0-only
#include <cassert>
#include <cstdio>
#include <cstring>
#include <strings.h>
extern "C" {
#include "mlan.h"
void *address_fixture(const t_u8 *);
mlan_status address_reply(mlan_ioctl_req *,unsigned);
}

using thread_call_t=unsigned *;
static void thread_call_enter(thread_call_t p) { ++*p; }
#include "StationAddress.inc"

int main() {
    unsigned good=0,bad=0;
    for (unsigned which=0;which<2;++which) for (unsigned fault=0;fault<=21;++fault) {
        StationAddress state{};
        const t_u8 local[]={2,9,8,7,6,5};
        memcpy(state.expected,local,6);
        void *adapter=address_fixture(local);
        unsigned wakes=0;
        state.issue(adapter,&wakes,true);
        for (unsigned phase=0;phase<2;++phase) {
            auto &req=phase ? state.getRequest : state.setRequest;
            auto &other=phase ? state.setRequest : state.getRequest;
            assert(wakes==phase+1 && state.poll(adapter,&wakes)==-1);
            assert(state.complete(&other,MLAN_STATUS_FAILURE));
            assert(state.poll(adapter,&wakes)==-1);
            const unsigned f=which==phase ? fault : 0;
            auto status=address_reply(&req,f<=12 ? f : 0);
            switch (f) {
            case 13: --req.buf_len; break;
            case 14: ++req.data_read_written; break;
            case 15: req.pbuf=other.pbuf; break;
            case 16: req.bss_index=1; break;
            case 17: req.status_code=1; break;
            case 18: req.action=other.action; break;
            case 19: req.req_id=MLAN_IOCTL_SCAN; break;
            case 20: status=MLAN_STATUS_FAILURE; break;
            case 21: ((mlan_ds_bss *)req.pbuf)->sub_command=MLAN_OID_BSS_START; break;
            }
            assert(state.complete(&req,status));
            assert(state.complete(&req,MLAN_STATUS_SUCCESS));
            int rc=state.poll(adapter,&wakes);
            if (f) {
                assert(rc==-2 && state.state()==StationAddress::failed && wakes==phase+1);
                ++bad;
                break;
            }
            if (!phase) assert(rc==-1 && wakes==2);
            else {
                assert(!rc && state.state()==StationAddress::idle);
                ++good;
            }
        }
    }
    assert(good==2 && bad==42);
    std::puts("MLAN station address: paired SET/GET, late callbacks and 42 rejected command or reply faults.");
}
