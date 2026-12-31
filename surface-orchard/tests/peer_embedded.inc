// SPDX-License-Identifier: GPL-2.0-only
#include "PeerFollowGap.h"
// Same synthetic Marvell envelope as the ordinary two-TLV path.
static void embedded_tick(t_u8 *ies,t_u32 tick)
{
    for (unsigned i=0;i<8;++i) (ies-8)[i]=(t_u8)(tick>>(8*(i&3)));
    const unsigned left=16-((tick%16384+1023)/1024);
    store16(ies+4,left);
    store16(ies+18,left);
    store16(ies+32,(t_u16)(1+tick/16384));
}

static unsigned embedded_length;
// Repack the normal synthetic action before appending its election.
static unsigned embedded_action(t_u8 *raw,unsigned bytes,unsigned length)
{
    assert(length==55 || length==71 || length==73);
    t_u8 *ies=raw+bytes-77;
    const unsigned trim=77-length-3;
    RxPD *r=(RxPD *)raw;
    wlan_mgmt_pkt *f=(wlan_mgmt_pkt *)(raw+r->rx_pkt_offset);
    ies[1]=length;
    __builtin_memmove(ies+36,ies+39,38);
    if (length==73) ies[74]=ies[75]=0;
    if (length==55) {
        const t_u32 counter=ies[32]+256u*ies[33];
        ies[37]=0;
        store16(ies+12,0x1800);
        __builtin_memset(ies+42,44,16);
        embedded_tick(ies,counter*16384+8192);
    }
    r->rx_pkt_length-=trim;
    f->frm_len-=trim;
    return bytes-trim;
}

static void embedded_size(mlan_buffer *p,unsigned bytes)
{
    RxPD *r=(RxPD *)(p->pbuf+p->data_offset);
    wlan_mgmt_pkt *f=(wlan_mgmt_pkt *)((t_u8 *)r+r->rx_pkt_offset);
    f->frm_len=16+bytes;
    r->rx_pkt_length=sizeof(*f)+f->frm_len;
    p->data_len=r->rx_pkt_offset+r->rx_pkt_length;
}

static void embedded_missed(const orchard_aw_timing *a,const orchard_peer_binding *link)
{
    const t_u64 period=16384000,start=5000000000;
    const orchard_follower original={.start_ns=start,.ordinal=(t_u64)a->counter+1};
    for (unsigned gap=1;gap<=5;++gap) {
        const t_u64 ordinal=(t_u64)a->counter+gap;
        const t_u64 target=start+gap*period,now=target-period/2;
        orchard_aw_timing b=*a;
        b.counter=(t_u16)ordinal;
        b.remaining=56-(ordinal%4)*16;
        orchard_follower f=original;
        assert(orchard_follow_confirm(&f,a,&b,link,now,target-1024000)==(gap<=4));
        if (gap<=4) {
            assert(f.locked && f.ordinal==ordinal && f.start_ns==target-period);
            assert(!orchard_follow_confirm(&f,a,&b,link,now,target));
        }
        f=original;
        assert(!orchard_follow_confirm(&f,a,&b,link,now,target+1024001));
        assert(!orchard_follow_confirm(&f,a,&b,link,now-period,target-period));
        assert(!orchard_follow_confirm(&f,a,&b,link,now,now));
        ++b.counter;
        assert(!orchard_follow_confirm(&f,a,&b,link,now,target));
        --b.counter;
        b.home^=1u<<(a->counter%16);
        assert(!orchard_follow_confirm(&f,a,&b,link,now,target));
        assert(!__builtin_memcmp(&f,&original,sizeof(f)));
    }
}

static void embedded_receipts(orchard_peer_binding link,const t_u8 fields[77])
{
    const t_u32 saved=adapter.rx_buf_size,old=station.curr_bss_params.bss_descriptor.channel;
    t_u8 bytes[384]={0};
    adapter.rx_buf_size=sizeof(bytes);
    station.curr_bss_params.bss_descriptor.channel=link.channel=44;
    mlan_buffer p={.pbuf=bytes,.data_offset=3,.bss_index=1,.orchard_association=link.association};
    orchard_stamp(&adapter,p.orchard_rx);
    t_u8 *raw=bytes+p.data_offset;
    RxPD *r=(RxPD *)raw;
    t_u8 *ies=raw+action_frame(raw,sizeof(bytes)-p.data_offset,&link,fields,6000000000,1)-77;
    r->rx_rate=5;
    __builtin_memcpy(ies+24,link.remote,6);
    __builtin_memcpy(ies+36,fields+39,38);
    const unsigned forms[]={71,73,55};
    unsigned samples=0;
    for (unsigned k=0;k<3;++k) {
        const unsigned simple=k==2,len=forms[k],n=len+3+43;
        ies[1]=len;
        __builtin_memset(ies+74,0,128);
        if (simple) {
            ies[37]=0;
            __builtin_memset(ies+42,44,16);
            store16(ies+12,0x1800);
            embedded_tick(ies,8192);
        }
        t_u8 *v=ies+len+6;
        v[-3]=24; v[-2]=40; v[-1]=0;
        __builtin_memset(v,0,40);
        __builtin_memcpy(v,link.remote,6);
        __builtin_memcpy(v+6,link.remote,6);
        v[12]=v[36]=9;
        v[20]=v[24]=4;
        orchard_aw_pending empty={0},slot={0};
        for (unsigned i=0;i<n;++i) {
            embedded_size(&p,i);
            assert(!orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link));
            assert(!__builtin_memcmp(&slot,&empty,sizeof(slot)));
        }
        embedded_size(&p,n);
        orchard_aw_timing bare={0};
        assert(!orchard_aw_decode(ies,n,44,&bare));
        assert(orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link)==16+n);
        assert(orchard_aw_direct_source(&slot.timing,&link) && slot.timing.home==0xffff &&
               slot.timing.remaining==56 && !slot.timing.counter &&
               slot.timing.form==(simple ? OrchardAwSimple : OrchardAwEmbedded));
        slot=empty;
        for (unsigned j=0;j<40;++j) {
            v[j]^=1;
            assert(!orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link));
            v[j]^=1;
        }
        ies[24]^=4; v[0]^=4; v[6]^=4;
        assert(!orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link));
        ies[24]^=4; v[0]^=4; v[6]^=4;
        __builtin_memcpy(ies+n,ies+len+3,43);
        embedded_size(&p,n+43);
        assert(!orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link));
        __builtin_memcpy(ies+n,fields+36,41);
        embedded_size(&p,n+41);
        assert(orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link)==(simple ? 0 : 16+n+41));
        slot=empty;
        ies[n+9]^=1;
        assert(!orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link));
        embedded_size(&p,n);
        if (len==73) {
            ies[75]=1;
            assert(!orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link));
            ies[75]=0;
        }
        if (!simple) continue;
        const int faults[]={-8,-7,-6,-5,-4,-3,-2,-1,4,5,7,12,13,18,19,32,33,34,35,36,37,38,39,40,41};
        for (unsigned i=0;i<sizeof(faults)/sizeof(*faults);++i) {
            ies[faults[i]]^=1;
            assert(!orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link));
            ies[faults[i]]^=1;
        }
        for (unsigned i=42;i<58;++i) {
            ies[i]=36;
            assert(!orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link));
            ies[i]=44;
        }
        for (unsigned rate=0;rate<256;++rate) {
            r->rx_rate=rate;
            assert(orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link)==
                   (rate>=5 && rate<=12 ? 16+n : 0));
            slot=empty;
        }
        r->rx_rate=5;
        r->rate_info=1;
        assert(!orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link));
        r->rate_info=0;
        for (unsigned i=0;i<65536;++i) {
            const t_u32 tick=0xc0000000u+i*16384+8192;
            embedded_tick(ies,tick);
            assert(orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link)==16+n);
            assert(slot.timing.counter==i && slot.timing.remaining==56-(i%4)*16);
            embedded_missed(&slot.timing,&link);
            assert(slot.stamp.early_ns<=6000000000 && slot.stamp.late_ns>=6000000000);
            orchard_aw_timing next=slot.timing;
            next.counter=(t_u16)(i+1);
            next.remaining=56-((i+1)%4)*16;
            assert(orchard_aw_continuous(&slot.timing,&next,&link));
            assert(orchard_aw_same_visit(&slot.timing,&next,&link)==(i%4!=3));
            next.home^=1u<<(i%16);
            assert(!orchard_aw_continuous(&slot.timing,&next,&link));
            assert(!orchard_aw_same_visit(&slot.timing,&next,&link));
            next.home=0xffff;
            next.sequence[2*(i%16)]^=1;
            assert(!orchard_aw_continuous(&slot.timing,&next,&link));
            next.sequence[2*(i%16)]^=1;
            next.form=OrchardAwExternal;
            assert(!orchard_aw_continuous(&slot.timing,&next,&link));
            ++samples;
            slot=empty;
        }
        for (unsigned i=0;i<16384;++i) {
            embedded_tick(ies,i);
            assert(orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link)==
                   (i>1024 && i<=13*1024 ? 16+n : 0));
            slot=empty;
        }
        embedded_tick(ies,8192);
        p.data_len=keep_fcs(raw,sizeof(bytes)-p.data_offset,p.data_len);
        assert(orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link)==16+n);
        slot=empty;
        ies[15]^=1;
        assert(!orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link));
    }
    adapter.rx_buf_size=saved;
    station.curr_bss_params.bss_descriptor.channel=old;
    printf("Embedded schedules: two class forms, %u compact ordinals, 16384 phases, 1-4 AW gaps; local RX clock only.\n",samples);
}
