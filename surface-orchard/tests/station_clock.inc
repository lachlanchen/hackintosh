// SPDX-License-Identifier: GPL-2.0-only
// Included by peer_radio.c with the single-station sources and no peer patches.
static t_void *owner(t_void *value,t_u32 *generation)
{
    assert(value==&adapter);
    *generation=clock_generation;
    return &clock_trial;
}

static void reset_station(void)
{
    assert(!locked && !mapped && !timer);
    __builtin_memset(&adapter,0,sizeof(adapter));
    __builtin_memset(&card,0,sizeof(card));
    __builtin_memset(&clock_trial,0,sizeof(clock_trial));
    __builtin_memset(&node,0,sizeof(node));
    tx=rx=(mlan_buffer){0};
    responses=completions=writes=0;
    clock_generation=5;
    now=1000000000;
    init();
    adapter.data_sent=MTRUE;
    adapter.callbacks.orchard_clock_owner=owner;
}

static unsigned read_clock(t_u32 generation)
{
    t_u64 out[4]={};
    orchard_tsf_status(&clock_trial,generation,out);
    if (out[0]==5) {
        assert(out[1] && out[2] && out[1]<=1000000 && out[2]<=1000000);
        assert(out[3] && out[3]<=65535);
    } else assert(!out[1] && !out[2] && !out[3]);
    return (unsigned)out[0];
}

enum bad_clock {
    Success, CorruptTag, ShortLength, RadioError, Silence, Rejoined, Scanning,
    Cancelled, NoStamp, Sentinel, Country, Channel, Station, AccessPoint,
    BadToken, ExtraData, OldStamp, Closing, LostPower, OtherPort, DirtyCommand,
    LongGap, Disagree, SameTime, ClockFaultCount
};

static void answer(unsigned i,t_u64 stamp,enum bad_clock fault)
{
    assert(writes==6 && !locked && mapped && timer && adapter.curr_cmd==&node);
    assert(!adapter.mlan_processing && card.cmd_buf && card.cmdrsp_buf==&rx);
    assert(read_clock(clock_generation)==1);
    assert(!orchard_tsf_arm(&clock_trial,clock_generation,now));
    assert(node.pioctl_buf==&clock_trial.io[i].request);
    assert(tx.data_len==20 && load16(out)==20 && load16(out+2)==MLAN_TYPE_CMD &&
           load16(out+4)==HostCmd_CMD_GET_TSF && load16(out+6)==16);
    for (unsigned byte=12;byte<20;++byte) assert(!out[byte]);
    __builtin_memcpy(in,out,20);
    store16(in+4,HostCmd_RET_BIT|HostCmd_CMD_GET_TSF);
    __builtin_memcpy(in+12,&stamp,sizeof(stamp));
    now+=100000;
    switch (fault) {
    case Success: break;
    case CorruptTag: in[8]^=1; break;
    case ShortLength: store16(in,19); break;
    case RadioError: store16(in+10,1); break;
    case Silence: now+=1000000; break;
    case Rejoined: ++clock_generation; break;
    case Scanning: adapter.scan_processing=MTRUE; break;
    case Cancelled: node.cmd_flag|=CMD_F_CANCELED; break;
    case NoStamp: __builtin_memset(in+12,0,8); break;
    case Sentinel: __builtin_memset(in+12,255,8); break;
    case Country: adapter.country_code[1]^=1; break;
    case Channel: ++station.curr_bss_params.bss_descriptor.channel; break;
    case Station: station.curr_addr[5]^=1; break;
    case AccessPoint: station.curr_bss_params.bss_descriptor.mac_address[5]^=1; break;
    case BadToken: ++clock_trial.io[i].request.reserved_1; break;
    case ExtraData: clock_trial.io[i].request.data_read_written=1; break;
    case OldStamp: clock_trial.io[i].data.param.misc_tsf=9; break;
    case Closing: station.port_open=MFALSE; break;
    case LostPower: adapter.radio_on=MFALSE; break;
    case OtherPort: station.bss_num=1; break;
    case DirtyCommand: out[13]=1; break;
    case LongGap: now+=65000001; break;
    case Disagree: in[16]^=1; break;
    case SameTime: __builtin_memcpy(in+12,&clock_trial.io[0].data.param.misc_tsf,8); break;
    default: assert(0);
    }
    ++responses;
    adapter.cmd_sent=MFALSE;
    mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
    assert(!adapter.mlan_processing && !adapter.cmd_resp_received && !locked);
    assert(completions==responses && adapter.data_sent);
}

static void sample(t_u64 stamp,unsigned reject,enum bad_clock fault)
{
    reset_station();
    assert(read_clock(clock_generation)==0 && !orchard_tsf_arm(&clock_trial,0,now));
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && writes==0);
    assert(orchard_tsf_arm(&clock_trial,clock_generation,now));
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    for (unsigned i=0;i<2;++i) {
        answer(i,stamp+100*i,reject==i ? fault : Success);
        if (reject==i && fault!=Success) break;
    }
    const unsigned expected=fault==Success ? 5 : fault==Silence ? 3 :
        fault==Disagree || fault==SameTime ? 4 : 2;
    assert(read_clock(clock_generation)==expected);
    assert(writes==8 && !timer && !mapped && !adapter.curr_cmd && !adapter.cmd_sent &&
           !card.cmd_buf && card.cmdrsp_buf==&rx && !node.pioctl_buf && !node.respbuf);
    assert(!orchard_tsf_arm(&clock_trial,clock_generation,now));
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && writes==8);
    assert(read_clock(clock_generation+1)==2);
}

#ifdef ORCHARD_RX_CLOSED
#include "station_observe.inc"
#endif
int main(void)
{
#ifdef ORCHARD_RX_CLOSED
    receipt_tests();
#endif
    for (unsigned i=0;i<256;++i) sample(0x100000000ULL+257*i,0,Success);
    unsigned failures=0;
    for (unsigned i=0;i<2;++i)
        for (unsigned f=1;f<ClockFaultCount;++f) {
            if (!i && f>=Disagree) continue;
            sample(0x123456780ULL,i,(enum bad_clock)f);
            ++failures;
        }
    for (unsigned i=0;i<6;++i) {
        reset_station();
        assert(orchard_tsf_arm(&clock_trial,clock_generation,now));
        switch (i) {
        case 0: clock_generation=0; break;
        case 1: now+=65000000; break;
        case 2: adapter.scan_processing=MTRUE; break;
        case 3: station.media_connected=MFALSE; break;
        case 4: adapter.callbacks.moal_get_boot_ktime=NULL; break;
        case 5: clock_trial.io[0].before=1; break;
        }
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        assert(read_clock(clock_generation)==2 && !writes && !completions && !timer && !mapped);
        ++failures;
    }
    printf("Station clock: 256 pairs and %u refused trials in single-station MLAN. Simulated replies only.\n",failures);
}
