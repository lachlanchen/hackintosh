// SPDX-License-Identifier: GPL-2.0-only
// Simulate the MOAL and scheduling boundaries. No device I/O or over-the-air data.
#include <assert.h>
#include <stdio.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"
#include "mlan_wmm.h"
#include "PeerTransmit.h"
#include "PeerTimebase.h"
#include "peer_control.inc"

static mlan_adapter a;
static mlan_private ports[2], replacement;
static orchard_tx_packet frames[2];
static t_u8 storage[2][MLAN_MIN_DATA_HEADER_LEN+1536] __attribute__((aligned(DMA_ALIGNMENT)));
static pmlan_buffer queue[2], pending[2];
static unsigned handed, completed[2], succeeded[2];
static t_u16 serial;
static t_u8 expected[1514];
static unsigned wireChecks, groupChecks;
static orchard_home_slot home={.start_ns=1000,.end_ns=12000,.worst_ns=500,
                                     .bssid={2,0,0,0,0,9},.channel=44};
static t_u64 now=2000;
static chan_freq_power_t region={.channel=44,.freq=5220};

static t_u64 opportunity(const orchard_peer_binding *link)
{
    const orchard_aw_grant remote={.peer=*link,.slot=home,.master={2,8,0,0,0,6}};
    orchard_local_aw local={.binding=*link,.revision=a.orchard_aw.latest+1,
        .open_ns=home.start_ns,.close_ns=home.end_ns,.counter=3,.country={'U','S'}};
    t_u8 schedule[400]={[0]=1,[5]=16,[6]=3,[7]=3,[9]=255};
    for (unsigned i=0;i<16;++i) {
        schedule[12+12*i]=1;
        schedule[16+12*i]=i?6:44;
        schedule[20+12*i]=i?10:18;
    }
    local.policy=sync_setup(&a,&remote,schedule);
    __builtin_memset(schedule,0,sizeof(schedule)); /* release source */
    assert(orchard_aw_replace(&a,&remote,&local));
    return local.revision;
}

static mlan_status boot_time(t_void *host, t_u64 *time)
{
    assert(host==ports);
    *time=now;
    return MLAN_STATUS_SUCCESS;
}

static void verify_wire(const t_u8 *head, unsigned length)
{
    const TxPD *pd=(const TxPD *)(head+PCIE_INTF_HEADER_LEN);
    assert(pd->tx_pkt_length>=70 && pd->tx_pkt_length<=sizeof(expected));
    assert(PCIE_INTF_HEADER_LEN+pd->tx_pkt_offset+pd->tx_pkt_length==length);
    const t_u8 *wire=(const t_u8 *)pd+pd->tx_pkt_offset;
    assert(!__builtin_memcmp(wire,expected,pd->tx_pkt_length));
    ++wireChecks;
    groupChecks+=wire[0]==0x33;
}
static mlan_status transport = MLAN_STATUS_PENDING;

// TDLS, rate overrides and power-save commands are outside this fixture.
sta_node *wlan_get_station_entry(mlan_private *p, t_u8 *mac)
{
    (void)p; (void)mac; assert(0); return NULL;
}
t_u8 wlan_ieee_rateid_to_mrvl_rateid(mlan_private *p, t_u16 rate, t_u8 *mac)
{
    (void)p; (void)rate; (void)mac; assert(0); return 0;
}
void wlan_request_cmd_lock(mlan_adapter *adapter) { (void)adapter; assert(0); }
void wlan_release_cmd_lock(mlan_adapter *adapter) { (void)adapter; assert(0); }

void wlan_wmm_add_buf_txqueue(pmlan_adapter adapter, pmlan_buffer p)
{
    assert(adapter==&a && p->bss_index<2 && !queue[p->bss_index]);
    queue[p->bss_index]=p;
}

t_u8 wlan_wmm_compute_driver_packet_delay(pmlan_private priv, const pmlan_buffer p)
{
    assert(priv==&ports[p->bss_index]);
    return 0;
}
int wlan_wmm_lists_empty(pmlan_adapter adapter) { (void)adapter; return 1; }
t_bool wlan_11h_radar_detected_tx_blocked(mlan_adapter *adapter)
{
    (void)adapter; assert(0); return MTRUE;
}
void wlan_free_mlan_buffer(pmlan_adapter adapter, pmlan_buffer p)
{
    (void)adapter; (void)p;
    assert(0 && "MOAL packet freed by wrong allocator");
}
static t_void *fill(t_void *host, t_void *p, t_u8 byte, t_u32 n)
{
    assert(host==ports);
    return __builtin_memset(p,byte,n);
}
static t_void *copy(t_void *host, t_void *dst, const t_void *src, t_u32 n)
{
    assert(host==ports);
    return __builtin_memcpy(dst,src,n);
}
static t_u16 read16(const void *src)
{
    t_u16 value;
    __builtin_memcpy(&value,src,sizeof(value));
    return value;
}

static mlan_status complete(t_void *owner, pmlan_buffer p, mlan_status status)
{
    assert(orchard_tx_owned(owner,p) && !orchard_tx_owned(&a,p));
    t_u32 port = 42;
    mlan_status result = orchard_tx_finish(owner,p,status,&port);
    assert(port<2 && p==&frames[port].packet && !orchard_tx_owned(owner,p));
    assert(orchard_tx_finish(owner,p,status,&port)==MLAN_STATUS_FAILURE);
    ++completed[port];
    succeeded[port] += result==MLAN_STATUS_SUCCESS;
    return result;
}

static mlan_status handoff(pmlan_private priv, t_u8 type, pmlan_buffer p, mlan_tx_param *param)
{
    unsigned i=p->bss_index;
    assert(i<2 && priv==&ports[i] && type==MLAN_TYPE_DATA && param);
    assert(!pending[i]);
    orchard_tx_packet *tx=&frames[i];
    assert(p==&tx->packet);
    const t_u8 *head=p->pbuf+p->data_offset;
    const TxPD *pd=(const TxPD *)(head+PCIE_INTF_HEADER_LEN);
    assert(pd->bss_num==0 && pd->bss_type==(i ? 2 : 0));
    assert(pd->tx_pkt_length==tx->length);
    assert((const t_u8 *)pd+pd->tx_pkt_offset==storage[i]+MLAN_MIN_DATA_HEADER_LEN);
    if (i) {
        assert(orchard_peer_ready(&a,tx));
        verify_wire(head,p->data_len);
    }
    if (transport==MLAN_STATUS_PENDING) pending[i]=p;
    ++handed;
    return transport;
}

static pmlan_buffer prepare(unsigned port, unsigned length)
{
    orchard_tx_packet *tx=&frames[port];
    assert(!tx->owner && !pending[port] && !queue[port]);
    __builtin_memset(tx,0,sizeof(*tx));
    if (port) {
        /* Reserve 16 extra bytes in the 802.3 length budget for peer framing. */
        const unsigned bytes=length<70 ? 54 : length-16;
        t_u8 eth[1498]={0};
        orchard_peer_binding link={.remote={2,3,4,5,6,7},.channel=44};
        orchard_stamp(&a,link.epoch);
        link.association=home.association=orchard_association(&a);
        __builtin_memcpy(link.local,ports[port].curr_addr,6);
        __builtin_memcpy(eth,link.remote,6);
        __builtin_memcpy(eth+6,link.local,6);
        eth[12]=0x86; eth[13]=0xdd;
        eth[14]=0x60; eth[18]=(bytes-54)>>8; eth[19]=(t_u8)(bytes-54);
        eth[20]=59; eth[21]=255;
        eth[22]=eth[38]=0xfe; eth[23]=eth[39]=0x80;
        eth[37]=3; eth[53]=2;
        if (serial&1) {
            static const t_u8 group[6]={0x33,0x33,0,0,0,0xfb};
            __builtin_memcpy(eth,group,6);
            eth[38]=0xff; eth[39]=2; eth[53]=0xfb;
        }
        for (unsigned i=54;i<bytes;++i) eth[i]=(t_u8)(i+serial);
        /* Independent expected wire bytes, including mixed endianness. */
        const t_u8 envelope[18]={
            (bytes+2)/256, (bytes+2)%256, 170,170,3,0,23,242,8,0,
            3,4,serial%256,serial/256,0,0,134,221
        };
        __builtin_memcpy(expected,eth,12);
        __builtin_memcpy(expected+12,envelope,sizeof(envelope));
        __builtin_memcpy(expected+30,eth+14,bytes-14);
        const unsigned limit=MLAN_MIN_DATA_HEADER_LEN+bytes+16;
        const t_u64 rev=opportunity(&link);
        assert(!orchard_peer_encode(tx,&a,storage[port],limit-1,&link,rev,serial,eth,bytes));
        assert(!orchard_peer_encode(tx,&a,storage[port],limit,&link,rev,serial,eth,53));
        assert(!orchard_peer_encode(tx,&a,storage[port],limit,&link,rev,serial,eth,1499));
        assert(!orchard_peer_encode(tx,&a,storage[port],limit,&link,rev,serial,storage[port]+16,bytes));
        assert(!orchard_peer_encode(tx,&a,storage[port],limit,&link,rev-1,serial,eth,bytes));
        assert(!orchard_peer_encode(tx,&a,storage[port],limit,&link,rev+1,serial,eth,bytes));
        assert(!tx->owner);
        assert(orchard_peer_encode(tx,&a,storage[port],limit,&link,rev,serial++,eth,bytes));
        assert(tx->length==bytes+16 && !__builtin_memcmp(tx->base+tx->offset+30,eth+14,bytes-14));
        return &tx->packet;
    }
    assert(orchard_tx_init(tx,ports,port,storage[port],sizeof(storage[port]),length));
    t_u8 *frame=tx->base+tx->offset;
    __builtin_memset(frame,0,length);
    frame[0]=2;
    __builtin_memcpy(frame+6,ports[port].curr_addr,6);
    frame[12]=0x86;
    frame[13]=0xdd;
    return &tx->packet;
}

static mlan_status dispatch(unsigned port)
{
    pmlan_buffer p=queue[port];
    assert(p);
    queue[port]=NULL;
    mlan_tx_param next={0};
    return wlan_process_tx(&ports[port],p,&next);
}

static void finish(unsigned port, mlan_status status)
{
    pmlan_buffer p=pending[port];
    assert(p);
    pending[port]=NULL;
    assert(wlan_write_data_complete(&a,p,status)==MLAN_STATUS_SUCCESS);
}

static void pair(unsigned length)
{
    for (unsigned i=0;i<2;++i) {
        pmlan_buffer p=prepare(i,length);
        assert(mlan_send_packet(&a,p)==MLAN_STATUS_PENDING && queue[i]==p);
        assert(mlan_send_packet(&a,p)==MLAN_STATUS_FAILURE);
        assert(dispatch(i)==MLAN_STATUS_PENDING);
    }
    // Release in reverse order, after the second interface has gone away.
    orchard_retire(&ports[1]);
    a.priv_num=1;
    a.priv[1]=NULL;
    finish(1,MLAN_STATUS_SUCCESS);
    finish(0,MLAN_STATUS_SUCCESS);
    a.priv[1]=&ports[1];
    a.priv_num=2;
    assert(orchard_publish(&ports[1]));
}

// Recycle the same pointer with the same MAC and BSS number. Closing
// only the peer must not disturb the station's queue.
static void rebind(unsigned slot)
{
    orchard_retire(&ports[slot]);
    if (!slot) assert(orchard_publish(&ports[0]));
    assert(orchard_publish(&ports[1]));
}

static void recycle_queued(void)
{
    for (unsigned i=0;i<2048;++i) {
        for (unsigned j=0;j<2;++j)
            assert(mlan_send_packet(&a,prepare(j,128))==MLAN_STATUS_PENDING);
        unsigned before=handed, station=completed[0], peer=completed[1];
        rebind(i%2);
        assert(dispatch(1)==MLAN_STATUS_FAILURE);
        if (i%2) {
            assert(dispatch(0)==MLAN_STATUS_PENDING);
            finish(0,MLAN_STATUS_SUCCESS);
        } else assert(dispatch(0)==MLAN_STATUS_FAILURE);
        assert(handed==before+(i%2) && completed[0]==station+1 && completed[1]==peer+1);
    }
}

// Exercise each decision boundary independently of another port's live queue.
static void before_queue(unsigned i)
{
    pmlan_buffer p=prepare(i,128);
    t_u8 *frame=p->pbuf+p->data_offset;
#define DENY(field, bad) do { \
    __typeof__(field) saved=(field); (field)=(bad); \
    assert(mlan_send_packet(&a,p)==MLAN_STATUS_FAILURE && !p->flags && !frames[i].binding); \
    (field)=saved; \
} while(0)
    DENY(p->bss_index,2);
    DENY(p->bss_index,1-i);
    DENY(p->bss_index,~(t_u32)0);
    DENY(a.priv_num,i);
    DENY(a.priv_num,3);
    DENY(a.priv[i],NULL);
    DENY(a.priv[i],&ports[1-i]);
    DENY(ports[i].bss_index,1-i);
    DENY(ports[i].adapter,NULL);
    DENY(ports[i].bss_role,MLAN_BSS_ROLE_UAP);
    DENY(ports[i].frame_type,0xff);
    DENY(ports[i].intf_hr_len,0);
    DENY(ports[i].ops.process_txpd,NULL);
    DENY(p->pdesc,NULL);
    DENY(p->buf_type,MLAN_BUF_TYPE_RAW_DATA);
    DENY(p->pbuf,NULL);
    DENY(p->data_offset,0);
    DENY(p->data_len,1515);
    DENY(frame[6],1);
    if (i) {
        DENY(a.priv[0],NULL);
        DENY(frame[12],0x08);
        DENY(frame[19],0);
        DENY(frame[29],0);
        DENY(frame[24],frame[24]^1);
        DENY(frames[i].peer.epoch[1],0);
        DENY(frames[i].peer.remote[0],1);
        DENY(frames[i].peer.channel,0);
        DENY(frames[i].peer.channel,149);
        DENY(frames[i].home.association,0);
        DENY(frames[i].peer.association,0);
        DENY(ports[0].port_open,0);
        DENY(ports[0].media_connected,0);
        DENY(ports[1].media_connected,1);
        DENY(ports[1].port_open,1);
        DENY(ports[0].tx_pause,1);
        DENY(ports[1].tx_pause,1);
        DENY(a.callbacks.moal_get_boot_ktime,NULL);
        DENY(a.scan_processing,1);
        DENY(a.remain_on_channel,1);
        DENY(a.radio_on,0);
        DENY(a.hs_activated,1);
        DENY(a.tx_lock_flag,1);
        DENY(frames[i].home.end_ns,~(t_u64)0);
        DENY(frames[i].home.worst_ns,0);
        DENY(frames[i].home.worst_ns,~(t_u64)0);
        DENY(now,1999);
        DENY(now,11501);
        DENY(ports[0].curr_addr[0],1);
        DENY(ports[0].curr_addr[5],2);
        ports[0].curr_addr[0]=0;
        DENY(ports[0].curr_addr[5],0);
        ports[0].curr_addr[0]=2;
    }
    for (unsigned kind=0;kind<256;++kind) {
        if (kind!=ports[i].bss_type) DENY(ports[i].bss_type,kind);
        for (unsigned number=1;number<256;++number) {
            t_u8 old=ports[i].bss_type;
            ports[i].bss_type=kind;
            DENY(ports[i].bss_num,number);
            ports[i].bss_type=old;
        }
    }
#undef DENY
    assert(!queue[0] && !queue[1] && mlan_send_packet(&a,p)==MLAN_STATUS_PENDING);
    assert(dispatch(i)==MLAN_STATUS_PENDING);
    finish(i,MLAN_STATUS_SUCCESS);
}

enum fault { WrongOwner, ChangedAddress, Replaced, Moved, WrongRole, WrongLength, Rebound,
             WrongDestination, WrongType, WrongSize, WrongOffset, PeerMagic, PeerSequence, PeerRemote, Faults };
static enum fault inject;

static t_void *modify(t_void *priv, pmlan_buffer p)
{
    t_u8 *head=wlan_ops_sta_process_txpd(priv,p);
    assert(head);
    TxPD *pd=(TxPD *)(head+PCIE_INTF_HEADER_LEN);
    switch (inject) {
    case Rebound: rebind(p->bss_index); break;
    case WrongDestination: ++pd->bss_num; break;
    case WrongType: pd->bss_type ^= 2; break;
    case WrongSize: ++pd->tx_pkt_length; break;
    case WrongOffset: ++pd->tx_pkt_offset; break;
    case PeerMagic: storage[1][MLAN_MIN_DATA_HEADER_LEN+22]^=1; break;
    case PeerSequence: storage[1][MLAN_MIN_DATA_HEADER_LEN+24]^=1; break;
    case PeerRemote: storage[1][MLAN_MIN_DATA_HEADER_LEN+1]^=1; break;
    default: assert(0);
    }
    return head;
}

static void after_queue(unsigned i)
{
    for (inject=WrongOwner;inject<Faults;++inject) {
        if (!i && inject>=PeerMagic) break;
        unsigned prior=completed[i], passed=succeeded[i], sent=handed;
        pmlan_buffer p=prepare(i,128);
        assert(mlan_send_packet(&a,p)==MLAN_STATUS_PENDING);
        replacement=ports[i];
        switch (inject) {
        case WrongOwner: p->bss_index=1-i; break;
        case ChangedAddress: ports[i].curr_addr[5]+=2; break;
        case Replaced: a.priv[i]=&replacement; break;
        case Moved: ++p->data_offset; break;
        case WrongRole: ports[i].bss_role=MLAN_BSS_ROLE_UAP; break;
        case WrongLength: ++p->data_len; break;
        default: ports[i].ops.process_txpd=modify;
        }
        assert(dispatch(i)==MLAN_STATUS_FAILURE);
        assert(handed==sent && completed[i]==prior+1 && succeeded[i]==passed);
        ports[i]=replacement;
        a.priv[i]=&ports[i];
    }
}

// File-local 8897 PCIe operations with simulated MMIO. Binding-12 uses the
// station callbacks over a host pool, older trees use index tokens.
#include "mlan_pcie.c"
#ifdef ORCHARD_STATION_RING
#include "station_ring.h"
#endif
static t_u64 deviceToken[2];
static mlan_pcie_card card;
static mlan_pcie_data_buf ring[MAX_TXRX_BD];
static t_u32 pushed, consumed;
static t_bool mapped[2], locked, counter_lock;
static unsigned transfers;
#ifdef ORCHARD_TX_DRAIN
static unsigned posts, drains;
#endif

static void write16(void *dst, t_u16 value) { __builtin_memcpy(dst,&value,2); }

static mlan_status lock(t_void *handle, t_void *obj)
{
    t_bool *held=obj==&a.bypass_pkt_count ? &counter_lock : &locked;
    assert(handle==ports && !*held);
    *held=MTRUE;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status unlock(t_void *handle, t_void *obj)
{
    t_bool *held=obj==&a.bypass_pkt_count ? &counter_lock : &locked;
    assert(handle==ports && *held);
    *held=MFALSE;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status map(t_void *handle, t_u8 *base, t_u64 *token, t_u32 length, t_u32 direction)
{
    assert(handle==ports && direction==PCI_DMA_TODEVICE);
    unsigned i=base==storage[0]+frames[0].packet.data_offset ? 0 : 1;
    assert(base==storage[i]+frames[i].packet.data_offset && !mapped[i]);
    assert(read16(base)==length && read16(base+2)==MLAN_TYPE_DATA);
    assert(length==frames[i].packet.data_len);
    if (i) verify_wire(base,length);
#ifdef ORCHARD_STATION_RING
    *token=station_test_map(base,length,direction);
    if (!*token) return MLAN_STATUS_FAILURE;
    assert(!__builtin_memcmp(base,station_test_device(*token,length),length));
#else
    *token=41+i;
#endif
    deviceToken[i]=*token;
    mapped[i]=MTRUE;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status unmap(t_void *handle, t_u8 *base, t_u64 token, t_u32 length, t_u32 direction)
{
    assert(handle==ports && direction==PCI_DMA_TODEVICE && token);
    unsigned i=token==deviceToken[0] ? 0 : 1;
    assert(deviceToken[i]==token);
    assert(mapped[i] && length==frames[i].packet.data_len);
    assert(base==storage[i]+frames[i].packet.data_offset);
#ifdef ORCHARD_STATION_RING
    assert(station_test_unmap(base,token,length,direction));
#endif
    mapped[i]=MFALSE;
    deviceToken[i]=0;
    ++transfers;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status publish(t_void *handle, t_u32 reg, t_u32 value)
{
    assert(handle==ports && reg==card.reg->reg_txbd_wrptr && locked);
    assert((value&0xffff)==card.rxbd_wrptr);
#ifdef ORCHARD_TX_DRAIN
    assert(posts==drains);
    ++posts;
#endif
    pushed=value>>TXBD_RW_PTR_START;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status observe(t_void *handle, t_u32 reg, t_u32 *value)
{
#ifdef ORCHARD_TX_DRAIN
    if (!reg) {
        assert(handle==ports && locked && card.txbd_pending && posts==drains+1);
        assert(card.txbd_wrptr==pushed);
        ++drains;
        *value=0;
        return MLAN_STATUS_SUCCESS;
    }
#endif
    assert(handle==ports && reg==card.reg->reg_txbd_rdptr);
    *value=(consumed<<TXBD_RW_PTR_START)|0x1b;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status pci_send(pmlan_private priv, t_u8 type, pmlan_buffer p, mlan_tx_param *next)
{
    assert(priv==&ports[p->bss_index] && type==MLAN_TYPE_DATA);
    return wlan_pcie_send_data(&a,type,p,next);
}

static unsigned pointer(unsigned count)
{
    return count%MAX_TXRX_BD | (((count/MAX_TXRX_BD)&1)<<10);
}

static void station_priority(void)
{
    a.callbacks.moal_spin_lock=lock;
    a.callbacks.moal_spin_unlock=unlock;
    a.bypass_pkt_count.plock=&a.bypass_pkt_count;
    enum { Sent, Pending, Fail, Cancel, MovedToPeer, Denied };
    for (int mode=Sent;mode<=Denied;++mode) {
        unsigned before=completed[0], passed=succeeded[0], peer=completed[1], sent=handed;
        pmlan_buffer peer_frame=prepare(1,80);
        assert(mlan_send_packet(&a,peer_frame)==MLAN_STATUS_PENDING);
        pmlan_buffer p=prepare(0,80);
        t_u8 *arp=p->pbuf+p->data_offset;
        arp[12]=8; arp[13]=6;
        assert(mlan_send_packet(&a,p)==MLAN_STATUS_PENDING);
        assert(!queue[0] && queue[1]==peer_frame && !wlan_bypass_tx_list_empty(&a));
        if (mode==MovedToPeer) p->bss_index=1;
        if (mode==Denied) ports[0].curr_addr[5]=3;
        transport=mode==Sent ? MLAN_STATUS_SUCCESS :
                  mode==Fail ? MLAN_STATUS_FAILURE : MLAN_STATUS_PENDING;
        if (mode==Cancel) wlan_cleanup_bypass_txq(&ports[0]);
        else wlan_process_bypass_tx(&a);
        if (mode==Pending) finish(0,MLAN_STATUS_SUCCESS);
        ports[0].curr_addr[5]=1;
        assert(wlan_bypass_tx_list_empty(&a) && !locked && !counter_lock);
        assert(completed[0]==before+1 && succeeded[0]==passed+(mode<=Pending));
        assert(handed==sent+(mode<=Fail) && queue[1]==peer_frame && completed[1]==peer);
        transport=MLAN_STATUS_PENDING;
        assert(dispatch(1)==MLAN_STATUS_PENDING);
        finish(1,MLAN_STATUS_FAILURE);
        assert(completed[1]==peer+1);
    }
}

static void exercise_ring(void)
{
    card.reg=&mlan_reg_pcie8897;
    a.card_type=CARD_TYPE_PCIE8897;
    a.pcard_pcie=&card;
    card.rxbd_wrptr=0x415;
    card.txrx_bd_size=MAX_TXRX_BD;
    for (unsigned i=0;i<MAX_TXRX_BD;++i)
        card.txbd_ring[i]=&ring[i];
    a.ops.host_to_card=pci_send;
    a.callbacks.moal_unaligned_access.moal_write_u16=write16;
    a.callbacks.moal_map_memory=map;
    a.callbacks.moal_unmap_memory=unmap;
    a.callbacks.moal_write_reg=publish;
    a.callbacks.moal_read_reg=observe;
    a.callbacks.moal_spin_lock=lock;
    a.callbacks.moal_spin_unlock=unlock;
#ifdef ORCHARD_TX_DRAIN
    a.card_type=0;
    assert(!orchard_tx_drain(&a));
    a.card_type=CARD_TYPE_PCIE8897;
    card.reg=NULL;
    assert(!orchard_tx_drain(&a));
    card.reg=&mlan_reg_pcie8897;
    a.callbacks.moal_read_reg=NULL;
    assert(!orchard_tx_drain(&a));
    a.callbacks.moal_read_reg=observe;
#endif
    for (unsigned n=0;n<4096;n+=2) {
        unsigned before[2]={succeeded[0],succeeded[1]};
        unsigned first=(n>>1)&1;
        for (unsigned j=0;j<2;++j) {
            unsigned i=first^j, slot=(n+j)%MAX_TXRX_BD;
#ifdef ORCHARD_STATION_RING
            if (n<8) {
                const unsigned done=completed[i], rd=card.txbd_rdptr, wr=card.txbd_wrptr;
                const t_bool busy=a.data_sent;
                assert(j || !busy);
                station_test_refuse_tx(n/2);
                assert(mlan_send_packet(&a,prepare(i,750))==MLAN_STATUS_PENDING);
                assert(dispatch(i)==MLAN_STATUS_FAILURE);
                assert(completed[i]==done+1 && succeeded[i]==before[i]);
                assert(!mapped[i] && !locked && card.txbd_pending==j && pushed==pointer(n+j));
#ifdef ORCHARD_TX_DRAIN
                assert(posts==n+j && drains==posts);
#endif
                assert(!card.tx_buf_list[slot] && !ring[slot].paddr);
                assert(a.data_sent==busy && rd==card.txbd_rdptr && wr==card.txbd_wrptr);
                if (j) assert(mapped[first] && ring[n%MAX_TXRX_BD].paddr==deviceToken[first]);
            }
#endif
            pmlan_buffer p=prepare(i,14+(n+j)%1501);
            assert(mlan_send_packet(&a,p)==MLAN_STATUS_PENDING);
            assert(dispatch(i)==MLAN_STATUS_PENDING);
            assert(pushed==pointer(n+j+1) && card.txbd_pending==j+1);
#ifdef ORCHARD_TX_DRAIN
            assert(posts==n+j+1 && drains==posts);
#endif
            assert(card.tx_buf_list[slot]==p && !locked);
            assert(ring[slot].paddr==deviceToken[i] && ring[slot].len==p->data_len);
            assert(ring[slot].flags==(MLAN_BD_FLAG_SOP|MLAN_BD_FLAG_EOP));
        }
        assert(wlan_pcie_send_data_complete(&a)==MLAN_STATUS_SUCCESS);
        assert(transfers==n && card.txbd_pending==2 && mapped[0] && mapped[1]);
        if (n%4) {
            consumed=pointer(n+1);
            assert(wlan_pcie_send_data_complete(&a)==MLAN_STATUS_SUCCESS);
            assert(transfers==n+1 && card.txbd_pending==1 && !mapped[first] && mapped[1-first]);
            assert(succeeded[first]==before[first]+1 && succeeded[1-first]==before[1-first]);
        }
        consumed=pushed;
        assert(wlan_pcie_send_data_complete(&a)==MLAN_STATUS_SUCCESS);
        assert(!card.txbd_pending && transfers==n+2 && !mapped[0] && !mapped[1]);
        assert(succeeded[0]==before[0]+1 && succeeded[1]==before[1]+1);
        assert(card.txbd_rdptr==pushed && !locked && !a.data_sent);
        for (unsigned j=0;j<2;++j) {
            unsigned slot=(n+j)%MAX_TXRX_BD;
            assert(!card.tx_buf_list[slot] && !ring[slot].paddr && !ring[slot].len);
        }
    }
}

static void home_changes(void)
{
    for (unsigned reason=0;reason<5;++reason) {
        assert(mlan_send_packet(&a,prepare(0,80))==MLAN_STATUS_PENDING);
        assert(mlan_send_packet(&a,prepare(1,80))==MLAN_STATUS_PENDING);
        unsigned before=handed, count=completed[1], passed=succeeded[1];
        switch (reason) {
        case 0: now=home.end_ns; break;
        case 1: ports[0].curr_bss_params.bss_descriptor.channel=149; break;
        case 2: ports[0].curr_bss_params.bss_descriptor.mac_address[5]++; break;
        case 3: a.scan_processing=1; break;
        case 4: orchard_association_changed(&ports[0]); break;
        }
        assert(dispatch(1)==MLAN_STATUS_FAILURE && completed[1]==count+1);
        assert(handed==before && succeeded[1]==passed);
        now=2000;
        ports[0].curr_bss_params.bss_descriptor.channel=home.channel;
        __builtin_memcpy(ports[0].curr_bss_params.bss_descriptor.mac_address,home.bssid,6);
        a.scan_processing=0;
        assert(dispatch(0)==MLAN_STATUS_PENDING);
        finish(0,MLAN_STATUS_SUCCESS);
    }
}

// A different revision can have identical channels and times. Once
// withdrawn, even the original owner cannot re-arm it for a queued frame.
enum change { Withdraw, Identical, Replay, Shorter, BadRequest, MissedCounter,
              MovedWindow, DifferentPeer, Passive, Country, ChangedBudget, SyncOff,
              SyncReplaced, WrongMaster, SyncRecordShort, PlanChanges };
static enum change policy;

static void change_policy(void)
{
    orchard_aw_state previous=a.orchard_aw;
    orchard_home_slot out;
    assert(previous.latest==frames[1].revision);
    switch (policy) {
    case Withdraw:
        orchard_aw_revoke(&a.orchard_aw);
        break;
    case Identical:
        assert(opportunity(&previous.remote.peer)==previous.latest+1);
        break;
    case Replay:
        assert(!orchard_aw_replace(&a,&previous.remote,&previous.local));
        break;
    case Shorter:
        ++previous.local.revision;
        assert(!orchard_aw_update(&a,&previous.remote.peer,OrchardSyncSequence,previous.request,399));
        assert(!orchard_aw_replace(&a,&previous.remote,&previous.local));
        previous.local.policy=sync_setup(&a,&previous.remote,previous.request);
        assert(!orchard_aw_replace(&a,&previous.remote,&previous.local));
        break;
    case BadRequest: a.orchard_aw.request[16]=149; break;
    case MissedCounter: a.orchard_aw.local.counter=4; break;
    case MovedWindow: ++a.orchard_aw.local.open_ns; break;
    case DifferentPeer: ++a.orchard_aw.remote.peer.remote[5]; break;
    case Passive: region.dynamic.flags=NXP_CHANNEL_PASSIVE; break;
    case Country: a.country_code[0]='C'; break;
    case ChangedBudget: ++a.orchard_aw.remote.slot.worst_ns; break;
    case SyncOff: {
        t_u8 off[12]={1};
        assert(orchard_aw_update(&a,0,OrchardSyncEnable,off,sizeof(off)));
        break;
    }
    case SyncReplaced:
        assert(orchard_aw_update(&a,&previous.remote.peer,OrchardSyncSequence,previous.request,400));
        assert(a.orchard_aw.policy!=previous.policy && !a.orchard_aw.local.revision);
        break;
    case WrongMaster: ++a.orchard_aw.control.master[5]; break;
    case SyncRecordShort: {
        t_u8 state[8]={1};
        assert(!orchard_aw_update(&a,&previous.remote.peer,OrchardSyncState,state,sizeof(state)));
        break;
    }
    default: assert(0);
    }
    if (policy<=Shorter) assert(!orchard_aw_slot(&a,frames[1].revision,&frames[1].peer,&out));
}

static t_void *after_build(t_void *priv,pmlan_buffer p)
{
    t_void *result=wlan_ops_sta_process_txpd(priv,p);
    assert(result && p->bss_index==1);
    change_policy();
    return result;
}

static void before_transport(t_void *handle,t_void *buf,t_u32 point)
{
    assert(handle==ports && buf==&frames[1].packet && point==4);
    change_policy();
}

static void retire_queued(void)
{
    for (unsigned phase=0;phase<4;++phase) {
        for (policy=Withdraw;policy<PlanChanges;++policy) {
            unsigned sent=handed, count=completed[1], passed=succeeded[1];
            assert(mlan_send_packet(&a,prepare(0,80))==MLAN_STATUS_PENDING);
            pmlan_buffer peer=prepare(1,100);
            if (!phase) {
                change_policy();
                assert(mlan_send_packet(&a,peer)==MLAN_STATUS_FAILURE && !queue[1] && !peer->flags);
                assert(completed[1]==count && !frames[1].binding);
                assert(complete(ports,peer,MLAN_STATUS_FAILURE)==MLAN_STATUS_FAILURE);
            } else {
                assert(mlan_send_packet(&a,peer)==MLAN_STATUS_PENDING);
                if (phase==1) change_policy();
                else if (phase==2) ports[1].ops.process_txpd=after_build;
                else {
                    a.callbacks.moal_tp_accounting=before_transport;
                    a.tp_state_on=MTRUE;
                }
                assert(dispatch(1)==MLAN_STATUS_FAILURE);
                a.tp_state_on=MFALSE;
                a.callbacks.moal_tp_accounting=NULL;
                ports[1].ops.process_txpd=wlan_ops_sta_process_txpd;
            }
            assert(!pending[1] && !queue[1] && !frames[1].revision);
            assert(handed==sent && completed[1]==count+1 && succeeded[1]==passed);
            assert(dispatch(0)==MLAN_STATUS_PENDING);
            finish(0,MLAN_STATUS_SUCCESS);
            region.dynamic.flags=0;
            a.country_code[0]='U';
        }
    }
}

static void timed_queue(void)
{
    const orchard_home_slot saved=home;
    orchard_clock_sample one={.epoch=orchard_epoch(&a,0),.association=orchard_association(&a),
                              .before_ns=999900,.after_ns=1000100,.tsf_us=1000,
                              .channel=home.channel,.token=1};
    __builtin_memcpy(one.bssid,home.bssid,6);
    orchard_clock_sample two=one;
    two.before_ns+=1000000;
    two.after_ns+=1000000;
    two.tsf_us+=1000;
    two.token++;
    now=two.after_ns;
    assert(orchard_clock_slot(&ports[0],&one,&two,3000,19384,100,100000,&home));
    now=home.start_ns;
    assert(mlan_send_packet(&a,prepare(0,80))==MLAN_STATUS_PENDING);
    assert(mlan_send_packet(&a,prepare(1,80))==MLAN_STATUS_PENDING);
    now=home.end_ns-home.worst_ns;
    assert(dispatch(1)==MLAN_STATUS_PENDING);
    finish(1,MLAN_STATUS_SUCCESS);
    assert(mlan_send_packet(&a,prepare(1,80))==MLAN_STATUS_PENDING);
    ++now;
    const unsigned sent=handed, count=completed[1];
    assert(dispatch(1)==MLAN_STATUS_FAILURE && completed[1]==count+1 && handed==sent);
    assert(dispatch(0)==MLAN_STATUS_PENDING);
    finish(0,MLAN_STATUS_SUCCESS);
    home=saved;
    now=2000;
}

int main(void)
{
    a.card_type=CARD_TYPE_PCIE8897;
    a.country_code[0]='U';
    a.country_code[1]='S';
    a.region_channel[0]=(region_chan_t){.valid=1,.band=BAND_A,.num_cfp=1,.pcfp=&region};
    a.priv_num=2;
    a.pmoal_handle=ports;
    a.callbacks.moal_memset=fill;
    a.callbacks.moal_memcpy=copy;
    a.callbacks.moal_unaligned_access.moal_read_u16=read16;
    a.callbacks.moal_send_packet_complete=complete;
    a.callbacks.moal_get_boot_ktime=boot_time;
    a.hw_status=WlanHardwareStatusReady;
    a.ps_state=PS_STATE_AWAKE;
    a.radio_on=MTRUE;
    ports[0].media_connected=ports[0].port_open=MTRUE;
    ports[0].bss_mode=MLAN_BSS_MODE_INFRA;
    ports[0].curr_bss_params.bss_descriptor.channel=home.channel;
    __builtin_memcpy(ports[0].curr_bss_params.bss_descriptor.mac_address,home.bssid,6);
    a.ops.host_to_card=handoff;
    for (unsigned i=0;i<2;++i) {
        mlan_private *p=a.priv[i]=&ports[i];
        p->adapter=&a;
        p->bss_index=i;
        p->bss_type=i ? MLAN_BSS_TYPE_WIFIDIRECT : MLAN_BSS_TYPE_STA;
        p->bss_role=MLAN_BSS_ROLE_STA;
        p->frame_type=MLAN_DATA_FRAME_TYPE_ETH_II;
        p->intf_hr_len=PCIE_INTF_HEADER_LEN;
        p->ops.process_txpd=wlan_ops_sta_process_txpd;
        p->curr_addr[0]=2;
        p->curr_addr[5]=i+1;
        util_init_list_head(ports,&p->bypass_txq,MFALSE,NULL);
        assert(orchard_publish(p));
    }
    orchard_association_changed(&ports[0]);
    for (unsigned n=14;n<=1514;++n) pair(n);
    assert(handed==3002 && completed[0]==1501 && completed[1]==1501);
    assert(succeeded[0]==1501 && succeeded[1]==1501);
    puts("Passed: 3002 host TX descriptors, reversed completions and peer detach.");
    for (unsigned i=0;i<2;++i) {
        before_queue(i);
        after_queue(i);
    }
    puts("Passed: 131070 wrong BSS identities and 25 stale or changed TX packets before handoff.");
    recycle_queued();
    puts("Passed: 2048 same-pointer interface resets, peer invalidation and station queue continuity.");
    station_priority();
    puts("Passed: six station priority-queue outcomes with an independent peer packet.");
    home_changes();
    puts("Passed: expired slot, channel change, roam, scan and same-AP reconnect drop queued peer data only.");
    retire_queued();
    printf("Passed: %u changes at enqueue, dequeue, TxPD and transport; station traffic preserved.\n",
           4u*PlanChanges);
    timed_queue();
    puts("Passed: projected TSF window, last eligible dispatch and one ns late with station continuity.");
    exercise_ring();
#ifdef ORCHARD_STATION_RING
    station_test_drained(4096,0,0);
    puts("Passed: eight pre-submit failures, idle and occupied rings retained and reused.");
#endif
    puts("Passed: 4096 simulated PCIe transfers, 128 wraps, partial and coalesced completions.");
    assert(wireChecks>=3549 && groupChecks>=1700);
    printf("Passed: %u byte-exact peer frames (%u multicast) after descriptor creation or simulated PCIe mapping.\n",
           wireChecks,groupChecks);
}
