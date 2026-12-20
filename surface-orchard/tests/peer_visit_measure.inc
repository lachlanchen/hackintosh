// SPDX-License-Identifier: GPL-2.0-only
#include "PeerVisitEvidence.h"

/* The two latches and the descriptor clock are generated independently
 * of the worker tick. Erase the entire receive buffer before confirmation. */
static orchard_visit_evidence visit_observation;
orchard_visit_evidence *visit_sample(unsigned kind,unsigned fault)
{
    orchard_visit_evidence *s=&visit_observation;
    const orchard_visit_wire *w=&adapter.orchard_policy.visit;
    const int home=!!w->submitted[1];
    assert(!s->owner && adapter.mlan_processing && w->home==TestStationHome && now>w->dispatched[home]+26000);
    const t_u8 channel=w->channel;
    orchard_peer_binding link={.remote={2,7,6,5,4,3},.channel=channel,
                                .association=orchard_association(&adapter)};
    orchard_stamp(&adapter,link.epoch);
    __builtin_memcpy(link.local,adapter.priv[1]->curr_addr,6);
    orchard_cross_event first={.binding=link,.serial=8,.generation=2,
        .before_ns=now-25200,.after_ns=now-24800,.stamp={1984900,1985100,0}};
    orchard_cross_event last={.binding=link,.serial=9,.generation=2,
        .before_ns=now+9800,.after_ns=now+10200,.stamp={2019900,2020100,0}};
    const t_u64 shift=!home || fault==33 ? 0 : fault==34 ? 98000 : fault==35 ? 102000 : 100000;
    if (home) {
        first.serial+=2;
        last.serial+=2;
        first.stamp.early_ns+=shift;
        first.stamp.late_ns+=shift;
        last.stamp.early_ns+=shift;
        last.stamp.late_ns+=shift;
    }
    t_u8 fields[77]={4,33,0};
    t_u8 *sync=fields+3,*seq=fields+39;
    sync[0]=sync[3]=channel;
    sync[1]=56;
    sync[5]=sync[11]=sync[13]=16;
    sync[17]=sync[18]=sync[19]=sync[20]=3;
    __builtin_memcpy(sync+21,link.remote,6);
    sync[27]=4;
    fields[36]=18; fields[37]=38;
    seq[0]=15; seq[1]=3; seq[3]=3; seq[4]=seq[5]=255;
    for (unsigned i=0;i<16;++i) {
        const int station_slot=(i%8)>=6;
        const t_u8 chosen=station_slot ? (kind==3 ? 40 : TestStationHome) : (i==8 ? 6 : channel);
        seq[6+i*2]=chosen;
        seq[7+i*2]=chosen==6 ? 81 : chosen==149 ? 124 : station_slot && kind==2 ? 128 : 115;
    }
    t_u8 bytes[520]={0};
    adapter.rx_buf_size=sizeof(bytes);
    mlan_buffer p={.pbuf=bytes,.data_offset=5,.bss_index=1,
                   .total_pcie_buf_len=sizeof(bytes),.orchard_association=link.association};
    orchard_stamp(&adapter,p.orchard_rx);
    t_u8 *raw=bytes+p.data_offset;
    unsigned n=action_frame(raw,sizeof(bytes)-p.data_offset,&link,fields,2000000+shift,kind&1);
    RxPD *r=(RxPD *)raw;
    r->rx_info=(channel<<5)|(channel==6 ? BAND_2GHZ : BAND_5GHZ);
    r->rx_rate=5;
    wlan_mgmt_pkt *f=(wlan_mgmt_pkt *)(raw+r->rx_pkt_offset);
    t_u8 *root=raw+n;
    root[0]=24;
    root[1]=40;
    __builtin_memcpy(root+3,link.remote,6);
    __builtin_memcpy(root+9,link.remote,6);
    root[15]=root[39]=9;
    root[23]=root[27]=4;
    p.data_len=n+43;
    f->frm_len+=43;
    r->rx_pkt_length+=43;
    const unsigned base=Rx_PD_SIZEOF((&adapter));
    if (home) {
        p.bss_index=0;
        r->bss_type=MLAN_BSS_TYPE_STA;
        r->flags|=RXPD_FLAG_UCAST_PKT;
        r->rx_info=(w->home<<5)|BAND_5GHZ;
        r->rx_pkt_type=0;
        r->rx_pkt_length=64;
        p.data_len=r->rx_pkt_offset+r->rx_pkt_length;
        __builtin_memset(f,0,64);
        __builtin_memcpy(f,station.curr_addr,6);
    }
    switch (fault) {
        case 1: p.data_len--; break;
        case 2: p.data_offset=(t_u32)-1; break;
        case 3: p.total_pcie_buf_len--; break;
        case 4: p.orchard_association++; break;
        case 5: p.orchard_rx[0]++; break;
        case 6: p.orchard_rx[1]++; break;
        case 7: p.bss_index^=1; break;
        case 8: r->bss_type=home ? MLAN_BSS_TYPE_WIFIDIRECT : MLAN_BSS_TYPE_STA; break;
        case 9: r->rx_pkt_type=home ? PKT_TYPE_MGMT_FRAME : 0; break;
        case 10: r->rx_info^=1; break;
        case 11: r->rx_info^=1<<5; break;
        case 12: raw[base+__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)]=1; break;
        case 13: if (home) raw[r->rx_pkt_offset]^=2; else f->wlan_header.addr2[3]^=1; break;
        case 14: if (home) r->flags&=~RXPD_FLAG_UCAST_PKT; else root[3]^=1; break;
        case 15: r->rx_pkt_offset++; break;
        case 16: r->rx_pkt_length--; break;
        case 17: first.before_ns=w->dispatched[home]; break;
        case 18: first.after_ns=now+1; break;
        case 19: first.binding.epoch[1]++; break;
    }
    if (home) assert(!orchard_visit_capture(s,&adapter,&p,sizeof(bytes),&first));
    else assert(!orchard_visit_home(s,&adapter,&p,sizeof(bytes),&first));
    const int accepted=(home ? orchard_visit_home : orchard_visit_capture)(s,&adapter,&p,sizeof(bytes),&first);
    if (!!accepted!=(!fault || fault>=20))
        fprintf(stderr,"Unexpected visit capture: channel %u kind %u case %u base %u\n",channel,kind,fault,base);
    if (!accepted) {
        assert(!s->owner);
        return NULL;
    }
    assert(!(home ? orchard_visit_home : orchard_visit_capture)(s,&adapter,&p,sizeof(bytes),&first));
    __builtin_memset(bytes,0xff,sizeof(bytes));
    s->last=last;
    s->ppm=50;
    switch (fault) {
        case 20: if (home) s->first.serial=9; else s->last.serial=first.serial; break;
        case 21: s->last.generation++; if (home) s->first.generation++; break;
        case 22: s->token++; break;
        case 23: s->last.binding.remote[1]++; break;
        case 24: s->last.before_ns=now; break;
        case 25: s->last.after_ns=now+40000; break;
        case 26: s->last.stamp.early_ns=s->received.late_ns; break;
        case 27: s->ppm=1001; break;
        case 28: s->country[0]^=1; break;
        case 29: s->last.era_ns=1; break;
        case 30: s->received.period_ns=1; break;
        case 31: s->first.binding.association++; break;
        case 32: s->first.before_ns=0; break;
        case 36: s->ppm++; break;
    }
    return s;
}

void visit_sample_done(void)
{
    assert(!visit_observation.owner && !visit_observation.copied_ns && !visit_observation.token);
}
