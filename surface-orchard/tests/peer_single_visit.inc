// SPDX-License-Identifier: GPL-2.0-only
// Two synthetic station-channel actions. Independently bracket both receive
// timestamps, then run a separate GET_TSF pair before considering a target.
static void visit_action(orchard_aw_observation *out,const orchard_peer_binding *link,
                         const t_u8 fields[77],t_u16 mask,t_u16 counter,t_u64 tsf)
{
    t_u8 raw[320]={0};
    const t_u64 device=(tsf+7654321)*1000;
    mlan_buffer p={.pbuf=raw,.bss_index=1,.orchard_association=link->association};
    orchard_stamp(&adapter,p.orchard_rx);
    p.data_len=action_frame(raw,sizeof(raw),link,fields,device,1);
    RxPD *r=(RxPD *)raw;
    r->rx_info=(36<<5)|BAND_5GHZ;
    r->rx_rate=5;
    wlan_mgmt_pkt *f=(wlan_mgmt_pkt *)(raw+r->rx_pkt_offset);
    t_u8 *ies=raw+p.data_len-77,*sync=ies+3;
    sync[0]=sync[3]=36;
    sync[1]=56-16*(counter&3);
    store16(sync+29,counter);
    __builtin_memcpy(sync+21,link->remote,6);
    for (unsigned i=0;i<16;++i) {
        ies[45+2*i]=(mask&(1u<<i)) ? 36 : 6;
        ies[46+2*i]=(mask&(1u<<i)) ? 128 : 81;
    }
    ies[77]=24;
    ies[78]=40;
    t_u8 *v=ies+80;
    __builtin_memcpy(v,link->remote,6);
    __builtin_memcpy(v+6,link->remote,6);
    v[12]=v[36]=9;
    v[20]=v[24]=4;
    p.data_len+=43;
    r->rx_pkt_length+=43;
    f->frm_len+=43;
    f->wlan_header.seq_ctl=(t_u16)(counter<<4);
    const orchard_rx_latch lo={*link,device-100000,tsf-101,tsf-99,0,0};
    const orchard_rx_latch hi={*link,device+100000,tsf+99,tsf+101,0,0};
    assert(orchard_aw_receive_time(out,&adapter,&p,sizeof(raw),link,&lo,&hi,100));
    assert(out->timing.counter==counter && out->timing.home==mask &&
           orchard_aw_direct_source(&out->timing,link) && out->confirmed==hi.last_us);
}

static void single_visit(orchard_peer_binding link,const t_u8 fields[77])
{
    const t_u32 old_size=adapter.rx_buf_size,old_home=station.curr_bss_params.bss_descriptor.channel;
    adapter.rx_buf_size=320;
    station.curr_bss_params.bss_descriptor.channel=link.channel=36;
    const t_u16 masks[]={1,0x5555,0xc0c0,0x8a83};
    unsigned projected=0;
    for (unsigned row=0;row<sizeof(masks)/sizeof(*masks);++row) {
        for (unsigned phase=0;phase<3;++phase) {
            orchard_clock_pair clocks={0};
            pair=&clocks;
            const t_ptr token=8001+row*6+phase*2;
            const t_u64 at=now/1000;
            orchard_aw_observation a={0},b={0};
            visit_action(&a,&link,fields,masks[row],65532+phase,at-16384);
            visit_action(&b,&link,fields,masks[row],65533+phase,at);
            now+=200000;
            exchange(&pair->io[0],token,now/1000,Valid);
            now+=900000;
            exchange(&pair->io[1],token,now/1000,Valid);
            orchard_aw_grant result={0};
            for (unsigned fault=0;fault<12;++fault) {
                orchard_aw_observation x=a,y=b;
                switch (fault) {
                case 0: x.timing.root_claim=0; break;
                case 1: y.timing.root_claim=0; break;
                case 2: ++x.timing.master[5]; ++y.timing.master[5]; break;
                case 3: ++y.binding.association; break;
                case 4: ++x.binding.epoch[0]; break;
                case 5: ++y.timing.guard; break;
                case 6: y.timing.sequence[1]=115; break;
                case 7: x.confirmed=y.early; break;
                case 8: y.confirmed=pair->io[1].sample.tsf_us+1; break;
                case 9: x.early-=5000; x.late-=5000; break;
                case 10: y.timing=x.timing; break;
                case 11: y.timing.primary_rate=4; break;
                }
                assert(!orchard_aw_project(pair,&station,&link,&x,&y,100,100000,&result));
                assert(!pair->consumed && !result.slot.end_ns);
            }
            const int success=orchard_aw_project(pair,&station,&link,&a,&b,100,100000,&result);
#ifdef ORCHARD_INTRA_EAW
            assert(success==(phase<2));
            if (!row && !phase) {
                for (unsigned i=0;i<65536;++i) {
                    orchard_aw_timing x=a.timing,y=b.timing;
                    x.counter=(t_u16)i;
                    y.counter=(t_u16)(i+1);
                    x.remaining=56-16*(i&3);
                    y.remaining=56-16*((i+1)&3);
                    assert(orchard_aw_same_visit(&x,&y,&link)==((i&3)<2));
                    y.counter=(t_u16)(i+2);
                    y.remaining=56-16*((i+2)&3);
                    assert(!orchard_aw_same_visit(&x,&y,&link));
                }
            }
#else
            assert(!success);
#endif
            if (success) {
                assert(pair->consumed && result.slot.channel==36 &&
                       result.slot.start_ns>(at+8192+1024)*1000 &&
                       result.slot.end_ns<(at+8192+16384-1024)*1000 &&
                       result.slot.start_ns<result.slot.end_ns);
                assert(!orchard_aw_project(pair,&station,&link,&a,&b,100,100000,&result));
                ++projected;
            } else assert(!pair->consumed && !result.slot.end_ns);
            pair=NULL;
        }
    }
    adapter.rx_buf_size=old_size;
    station.curr_bss_params.bss_descriptor.channel=old_home;
    printf("Single-visit station 36: %u/12 projections, 144 refusals. No transmission.\n",projected);
}
