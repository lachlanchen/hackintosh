// SPDX-License-Identifier: GPL-2.0-only
// Generated local schedule and bounded owner window, never an Apple IOCTL.
static void timeline(const orchard_aw_grant *remote,const t_u8 fields[77])
{
    t_u8 buf[401]={0},*r=buf+1;
    r[0]=1; r[5]=16; r[6]=r[7]=3; r[9]=255;
    for (unsigned i=0;i<16;++i) r[12+i*12]=1;
    t_u16 mask=0;
    for (unsigned bits=0;bits<65536;++bits) {
        for (unsigned j=0;j<16;++j) {
            const int on=!!(bits&(1u<<j));
            r[16+12*j]=on ? 44 : 6;
            r[20+12*j]=on ? 0x12 : 0x0a;
        }
        assert(orchard_local_mask(r,400,44,&mask)==!!bits);
        assert(mask==(t_u16)bits);
        assert(orchard_local_mask(r,400,6,&mask)==(bits!=65535));
        if (bits!=65535) assert(mask==(t_u16)~bits);
        mask=0;
    }
    for (unsigned n=0;n<400;++n) assert(!orchard_local_mask(r,n,44,&mask));
    assert(!orchard_local_mask(r,401,44,&mask) && !mask);
    for (unsigned i=0;i<12+16*12;++i) for (unsigned bit=0;bit<8;++bit) {
        r[i]^=1u<<bit;
        const int active=i>=12 && i%12==8 && bit==7;
        const int gap=i>=12 && i%12==4 && (bit==2 || bit==3); // 44 -> 40 or 36
        assert(orchard_local_mask(r,400,44,&mask)==(active || gap));
        if (gap) assert(mask==(t_u16)~(1u<<(i/12-1)));
        r[i]^=1u<<bit;
    }
    assert(orchard_local_mask(r,400,44,&mask) && mask==65535);

    // Only a matching eligible primary may contribute to the home mask.
    static const t_u8 group[]={36,40,44,48,149,153,157,161};
    unsigned mixed=0;
    for (unsigned ch=0;ch<=255;++ch) for (unsigned flag=0;flag<=255;++flag) {
        r[16]=(t_u8)ch;
        r[20]=(t_u8)flag;
        const int valid=ch==6 ? (flag==10 || flag==138) :
            (flag==18 || flag==146) && __builtin_memchr(group,ch,sizeof(group))!=NULL;
        assert(orchard_local_mask(r,400,44,&mask)==valid);
        if (valid) {
            assert(mask==(ch==44 ? 65535 : 65534));
#ifdef ORCHARD_HOME_36
            if (ch==36) {
                assert(orchard_local_mask(r,400,36,&mask) && mask==1);
            } else
#endif
            if (ch!=6 && ch!=44 && ch!=149) assert(!orchard_local_mask(r,400,(t_u8)ch,&mask));
            ++mixed;
        }
    }
    assert(mixed==18);
    r[16]=44;
    r[20]=0x12;
    puts("Mixed schedule: 65536 channel and flag pairs; no infrastructure-only grants.");

    chan_freq_power_t region={.channel=44,.freq=5220};
    adapter.country_code[0]='U';
    adapter.country_code[1]='S';
    adapter.region_channel[0]=(region_chan_t){.valid=1,.band=BAND_A,.num_cfp=1,.pcfp=&region};
    check_phase(remote,r);
    orchard_local_aw owner={.binding=remote->peer,.revision=9,.counter=65535,.country={'U','S'},
        .open_ns=remote->slot.start_ns+100000,.close_ns=remote->slot.end_ns-100000};
    orchard_home_slot slot={0};
    assert(owner.open_ns+remote->slot.worst_ns<owner.close_ns);
    // Only the last of the sixteen positions remains on the AP channel.
    for (unsigned i=0;i<15;++i) {
        r[16+12*i]=i%2 ? 149 : 36;
        r[20+12*i]=0x92;
    }
    for (unsigned n=0;n<65536;++n) {
        owner.counter=(t_u16)n;
        assert(orchard_aw_overlap(&adapter,remote,&owner,9,r,400,&slot)==((n%64)>=60));
    }
    assert(slot.start_ns==owner.open_ns && slot.end_ns==owner.close_ns);
    for (unsigned i=0;i<23;++i) {
        orchard_local_aw local=owner;
        orchard_aw_grant prior=*remote;
        chan_freq_power_t old=region;
        orchard_home_slot bad={.association=15};
        switch (i) {
        case 0: ++local.revision; break;
        case 1: ++local.binding.association; break;
        case 2: ++local.binding.epoch[1]; break;
        case 3: ++local.country[0]; break;
        case 4: local.open_ns=local.close_ns; break;
        case 5: local.close_ns=local.open_ns+16384001; break;
        case 6: local.close_ns=local.open_ns+slot.worst_ns-1; break;
        case 7: local.open_ns=prior.slot.end_ns; local.close_ns=local.open_ns+500000; break;
        case 8: local.open_ns=0; break;
        case 9: ++prior.slot.association; break;
        case 10: ++prior.slot.channel; break;
        case 11: ++prior.slot.bssid[3]; break;
        case 12: prior.slot.worst_ns=0; break;
        case 13: prior.slot.end_ns=prior.slot.start_ns+16384001; break;
        case 14: ++region.freq; break;
        case 15: region.passive_scan_or_radar_detect=1; break;
        case 16: region.dynamic.blacklist=1; break;
        case 17: region.dynamic.flags=NXP_CHANNEL_DISABLED; break;
        case 18: region.dynamic.flags=NXP_CHANNEL_DFS; break;
        case 19: region.dynamic.flags=NXP_CHANNEL_PASSIVE; break;
        case 20: region.dynamic.dfs_state=2; break;
        case 21: ++local.counter; break;
        case 22: ++prior.peer.remote[5]; break;
        }
        assert(!orchard_aw_overlap(&adapter,&prior,&local,9,r,400,&bad));
        assert(bad.association==15 && !bad.start_ns);
        region=old;
    }
    t_u64 accepted=0;
    static t_u8 memory[MLAN_MIN_DATA_HEADER_LEN+70] __attribute__((aligned(DMA_ALIGNMENT)));
    orchard_tx_packet packet={0};
    t_u8 eth[54]={[12]=0x86,[13]=0xdd,[14]=0x60,[20]=59,[21]=255,
        [22]=0xfe,[23]=0x80,[37]=3,[38]=0xfe,[39]=0x80,[53]=2};
    __builtin_memcpy(eth,remote->peer.remote,6);
    __builtin_memcpy(eth+6,remote->peer.local,6);
    ingress_cases(remote,owner,r,fields);
    controls(remote,owner,r);
    owner.policy=sync_setup(&adapter,remote,r);
    assert(orchard_aw_replace(&adapter,remote,&owner));
    now=owner.open_ns-1;
    assert(!orchard_aw_present(&adapter,remote,&owner,9,r,400,0,&accepted) && !accepted);
    assert(!orchard_peer_encode(&packet,&adapter,memory,sizeof(memory),&remote->peer,9,0,eth,sizeof(eth)));
    ++now;
    assert(orchard_aw_present(&adapter,remote,&owner,9,r,400,0,&accepted) && accepted==now);
    check_answers(remote,&owner,r);
#ifdef ORCHARD_HOST_MAILBOX
    check_publication(remote,&owner);
#endif
    assert(orchard_peer_encode(&packet,&adapter,memory,sizeof(memory),&remote->peer,9,0,eth,sizeof(eth)));
    assert(packet.home.start_ns==owner.open_ns && packet.home.end_ns==owner.close_ns &&
           packet.admitted_ns==accepted && packet.revision==9);
    assert(!orchard_aw_present(&adapter,remote,&owner,10,r,400,accepted,NULL));
    now=owner.close_ns-slot.worst_ns;
    assert(orchard_aw_present(&adapter,remote,&owner,9,r,400,accepted,NULL));
    assert(orchard_peer_ready(&adapter,&packet));
    ++now;
    assert(!orchard_aw_present(&adapter,remote,&owner,9,r,400,accepted,NULL));
    assert(!orchard_peer_ready(&adapter,&packet));
    t_u32 port=0;
    assert(orchard_tx_finish(adapter.pmoal_handle,&packet.packet,MLAN_STATUS_FAILURE,&port)==MLAN_STATUS_FAILURE);
    assert(port==1 && !packet.owner && !packet.revision);
    for (unsigned i=0;i<6;++i) {
        t_u8 update[400];
        const unsigned n=sync_input(remote,i,update,r);
        assert(orchard_aw_update(&adapter,&remote->peer,fields_sync[i],update,n));
        assert(!adapter.orchard_aw.local.revision);
        ++owner.revision;
        assert(!orchard_aw_replace(&adapter,remote,&owner)); // old phase, fresh slot number
        owner.policy=orchard_aw_policy(&adapter,&remote->peer);
        assert(!orchard_aw_replace(&adapter,remote,&owner)); // consumed on failure
        ++owner.revision;
        assert(orchard_aw_replace(&adapter,remote,&owner));
    }
    assert(owner.revision==21);
    adapter.orchard_aw.policy=~(t_u64)0;
    assert(!orchard_aw_update(&adapter,&remote->peer,OrchardSyncSequence,r,400));
    assert(!adapter.orchard_aw.control.seen && !adapter.orchard_aw.local.revision);
    assert(!orchard_aw_policy(&adapter,&remote->peer));
    assert(adapter.orchard_aw.policy==~(t_u64)0);
    --now; /* Isolate reconnect at an otherwise eligible instant. */
    orchard_association_changed(&station);
    assert(adapter.orchard_aw.latest==21 && !adapter.orchard_aw.local.revision);
    assert(!orchard_aw_policy(&adapter,&remote->peer));
    for (unsigned i=0;i<400;++i) assert(!adapter.orchard_aw.request[i]);
    assert(!orchard_aw_present(&adapter,remote,&owner,9,r,400,accepted,NULL));
    owner.revision=~(t_u64)0;
    assert(!orchard_aw_replace(&adapter,remote,&owner));
    owner.revision=1;
    assert(!orchard_aw_replace(&adapter,remote,&owner));
    assert(adapter.orchard_aw.latest==~(t_u64)0 && !adapter.orchard_aw.local.revision);
    adapter.region_channel[0]=(region_chan_t){0};
    puts("Passed: local 400-byte AW schedule, 65536 masks and counters, regulatory changes and local/peer overlap.");
}
