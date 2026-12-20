// SPDX-License-Identifier: GPL-2.0-only
// Full station IOCTL and response interrupt on the paired test adapter.
static void sample_command(unsigned index,t_u64 value,enum fault problem,unsigned change)
{
    const int count=completions;
    orchard_policy_query *q=&adapter.orchard_policy;
    orchard_tsf_trial *t=&q->sample;
    orchard_tsf_io *io=&t->io[index];
    assert(!orchard_host_sample_result(&adapter) && !timer && !mapped && writes==8);
    writes=0;
    now+=200000;
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    assert(mapped && timer && writes==6 && adapter.curr_cmd==&node);
    assert(node.priv==&station && node.pioctl_buf==&io->request && !q->witnessed[index]);
    assert(!load16(out+10) && !load32(out+12) && !load32(out+16));
    assert(!HostCmd_GET_BSS_TYPE(load16(out+8)) && !HostCmd_GET_BSS_NO(load16(out+8)));
    if (index) assert(orchard_host_policy_return(&adapter,&t->io[0].request,MLAN_STATUS_FAILURE));
    assert(orchard_tsf_phase(t)==(index ? ORCHARD_TSF_SECOND : ORCHARD_TSF_FIRST));
    clock_response(value,problem);
    switch (change) {
        case 0: break;
        case 1: adapter.country_code[0]^=1; break;
        case 2: adapter.priv[1]->curr_addr[1]^=1; break;
        case 3: io->request.reserved_1++; break;
        case 4: adapter.fw_cap_info=0; break;
        case 5: orchard_secondary_cancel(&startup); break;
        case 6: node.orchard_cmd[1]^=2; break;
        case 7: station.curr_bss_params.bss_descriptor.channel=40; break;
        case 8: out[12]=1; break;
        case 9: q->witnessed[index]=value; break;
        case 10: station.port_open=MFALSE; break;
        default: assert(0);
    }
    adapter.cmd_sent=MFALSE;
    mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
    assert(!adapter.mlan_processing && !adapter.cmd_resp_received && adapter.data_sent);
    assert(!locked && !timer && !mapped && completions==count+1 && writes==8);
    assert(!adapter.curr_cmd && card.cmdrsp_buf==&rx && !node.pioctl_buf && !node.respbuf);
}

// After the initial dispatch the only events are the three command responses.
static void quiet_station_clock(unsigned shared,unsigned enabled)
{
    policy_start_mode(shared,1);
    const int before=completions;
    sample_clock_moves=1;
    policy_queue(enabled);
    const orchard_tsf_trial *t=&adapter.orchard_policy.sample;
    for (unsigned i=0;i<2;++i) {
        assert(!orchard_host_sample_result(&adapter) && !locked && timer && mapped && writes==6);
        assert(adapter.curr_cmd==&node && node.priv==&station && node.pioctl_buf==&t->io[i].request);
        assert(!HostCmd_GET_BSS_TYPE(load16(out+8)) && !HostCmd_GET_BSS_NO(load16(out+8)));
        assert(!load16(out+10) && !load32(out+12) && !load32(out+16));
        clock_response(1000000+100*i,Valid);
        adapter.cmd_sent=MFALSE;
        mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        assert(!adapter.mlan_processing && !adapter.cmd_resp_received && adapter.data_sent);
    }
    assert(!adapter.curr_cmd && !timer && !mapped && !locked && writes==8 && completions==before+3);
    const t_u64 result=orchard_host_sample_result(&adapter);
    assert((result>>40)==((5u<<16)|100));
    for (unsigned i=0;i<2;++i) {
        const t_u64 width=(result>>(i*20))&0xfffffu;
        assert(width==t->io[i].after-t->io[i].before && width>=100000 && width<101000);
    }
    sample_clock_moves=0;
}

static void sample_station_clock(void)
{
    unsigned accepted=0,rejected=0;
    const t_u64 tick=0x3456789abcdef0ULL;
    assert(!orchard_host_sample_arm(NULL,1) && !orchard_host_sample_result(NULL));
    for (unsigned f=0;f<4;++f) {
        const unsigned shared=f&1,enabled=f>>1;
        quiet_station_clock(shared,enabled);
        for (unsigned pass=0;pass<2;++pass) {
            for (unsigned fault=0;fault<19;++fault) {
                policy_start_mode(shared,1);
                policy_queue(enabled);
                orchard_policy_query *q=&adapter.orchard_policy;
                assert(orchard_tsf_phase(&q->sample)==ORCHARD_TSF_READY);
                if (pass) sample_command(0,tick,Valid,0);
                sample_command(pass,tick+pass*300,fault<=8 ? (enum fault)fault : Valid,
                               fault<=8 ? 0 : fault-8);
                t_u64 result=orchard_host_sample_result(&adapter);
                if (!fault && !pass) {
                    assert(!result);
                    sample_command(1,tick+300,Valid,0);
                    result=orchard_host_sample_result(&adapter);
                }
                if (fault) {
                    assert(result==((t_u64)(fault==Late ? 3 : 2)<<56));
                    ++rejected;
                } else {
                    assert(result==(((t_u64)5<<56)|((t_u64)300<<40)|((t_u64)100000<<20)|100000));
                    ++accepted;
                }
                assert(orchard_host_policy_phase(&adapter)==
                       (enabled ? ORCHARD_POLICY_ENABLED : ORCHARD_POLICY_DISABLED));
                assert(!orchard_host_sample_arm(&adapter,now));
                assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
                assert(result==orchard_host_sample_result(&adapter) && writes==8);
            }
        }
        for (unsigned bad=0;bad<6;++bad) {
            policy_start_mode(shared,1);
            policy_queue(enabled);
            sample_command(0,tick,Valid,0);
            if (bad<2) {
                sample_command(1,bad ? tick+6000 : tick,Valid,0);
                assert(orchard_host_sample_result(&adapter)==((t_u64)4<<56));
            } else {
                if (bad==2) ++adapter.orchard_policy.sample.io[0].data.param.misc_tsf;
                // READY would run the other worker and retire it before our turn.
                if (bad==3) trial_owner.phase=ORCHARD_TSF_FIRST;
                if (bad==4) now+=65000000;
                if (bad==5) orchard_association_changed(&station);
                now+=100000;
                assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
                assert(orchard_host_sample_result(&adapter)==((t_u64)2<<56));
                if (bad==3) assert(trial_owner.phase==ORCHARD_TSF_FIRST);
                trial_owner.phase=ORCHARD_TSF_IDLE;
            }
            assert(!adapter.curr_cmd && !mapped && !timer);
            ++rejected;
        }
    }
    printf("Paired station time: %u matches, 4 quiet stations, %u rejections. No peer clock or RF change.\n",accepted,rejected);
}
