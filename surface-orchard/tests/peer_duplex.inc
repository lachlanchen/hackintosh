// SPDX-License-Identifier: GPL-2.0-only
// Both directions share the same 8897 descriptor pointers. The ICMPv6
// responder exists only in the fixture, in place of XNU's packet callback.
static mlan_status duplex_map(t_void *ctx,t_u8 *bytes,t_u64 *token,t_u32 len,t_u32 dir)
{
    if (dir==PCI_DMA_FROMDEVICE) return rx_map(ctx,bytes,token,len,dir);
    return dispatch_map(ctx,bytes,token,len,dir);
}

static mlan_status duplex_read(t_void *ctx,t_u32 reg,t_u32 *value)
{
#ifdef ORCHARD_TX_DRAIN
    if (!reg) return dispatch_read(ctx,reg,value);
#endif
    assert(ctx==&adapter && reg==card.reg->reg_txbd_rdptr && reg==card.reg->reg_rxbd_rdptr);
    *value=(peer_tx.consumer<<TXBD_RW_PTR_START)|ring_position(ingress.progressed);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status duplex_write(t_void *ctx,t_u32 reg,t_u32 value)
{
    if (peer_tx.address) return dispatch_write(ctx,reg,value);
    assert((value>>TXBD_RW_PTR_START)==card.txbd_wrptr);
    return rx_write(ctx,reg,value&0xffffu);
}

static unsigned echo_checksum(const t_u8 *ip,unsigned len)
{
    // IPv6 pseudo-header and an even-length ICMPv6 request or reply.
    assert(len>=8 && !(len&1) && ip[6]==58 && ip[4]*256u+ip[5]==len);
    unsigned sum=len+58;
    for (unsigned i=8;i<40+len;i+=2) sum+=ip[i]*256u+ip[i+1];
    while (sum>>16) sum=(sum&0xffffu)+(sum>>16);
    return (~sum)&0xffffu;
}

static void echo_seal(t_u8 *ip,unsigned len)
{
    ip[42]=ip[43]=0;
    const unsigned checksum=echo_checksum(ip,len);
    ip[42]=(t_u8)(checksum>>8);
    ip[43]=(t_u8)checksum;
}

void peer_echo(const uint8_t *input,unsigned n,uint8_t *out)
{
    assert(input_probe && input_probe->receiving && adapter.orchard_rx_servicing);
    assert(!locked && n==peer_tx.count && n>=62 && n<=OrchardOutMax);
    assert(input[54]==128 && !input[55] && !echo_checksum(input+14,n-54));
    __builtin_memcpy(out,input,n);
    __builtin_memcpy(out,input+6,6);
    __builtin_memcpy(out+6,input,6);
    __builtin_memcpy(out+22,input+38,16);
    __builtin_memcpy(out+38,input+22,16);
    out[54]=129;
    echo_seal(out+14,n-54);
    assert(!__builtin_memcmp(out,peer_tx.ethernet,n));
}

static void check_duplex(orchard_probe *p,const orchard_aw_grant *g)
{
    const mlan_callbacks saved=adapter.callbacks;
    const unsigned start=peer_tx.posted,finished=peer_tx.finished,maps=peer_tx.maps;
    const unsigned failed=peer_tx.failed,received=ingress.released;
    assert(!peer_tx.address && !peer_tx.consumer && !ingress.detached && !output_live);
    adapter.callbacks.moal_read_reg=duplex_read;
    adapter.callbacks.moal_write_reg=duplex_write;
    adapter.callbacks.moal_map_memory=duplex_map;
    adapter.callbacks.moal_recv_packet=delivery_callback;
    adapter.pmlan_rx_lock=&locked;
    adapter.priv[1]->rx_pkt_info=1;
    adapter.priv[1]->ops.process_rx_packet=wlan_ops_sta_process_rx_packet;
    ingress.link=&g->peer;
    input_probe=p;
    input_case=22;
    for (unsigned i=0;i<EchoTurns;++i) {
        const unsigned n=peer_tx.count=(i&1) ? OrchardOutMax : 62;
        peer_tx.sequence=p->out_sequence;
        mlan_buffer *buf=fill_arrival(n-54);
        RxPD *pd=(RxPD *)(rx_device_bytes(buf)+PCIE_INTF_HEADER_LEN);
#ifdef ORCHARD_PEER_RX_INFO
        // Alternate length and metadata independently through both
        // descriptor wraps, not just the single-buffer receive test.
        if (i&2) {
            t_u8 *extra=(t_u8 *)pd+pd->rx_pkt_offset;
            assert(pd->rx_pkt_offset==Rx_PD_SIZEOF((&adapter)) &&
                   pd->rx_pkt_offset+sizeof(rxpd_extra_info)+pd->rx_pkt_length<=RxBytes-PCIE_INTF_HEADER_LEN);
            __builtin_memmove(extra+sizeof(rxpd_extra_info),extra,pd->rx_pkt_length);
            __builtin_memset(extra,0,sizeof(rxpd_extra_info));
            extra[__builtin_offsetof(rxpd_extra_info,flags)]=0x40;
            pd->flags=RXPD_FLAG_UCAST_PKT|RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA;
            pd->rx_pkt_offset+=sizeof(rxpd_extra_info);
            store16(rx_device_bytes(buf),PCIE_INTF_HEADER_LEN+pd->rx_pkt_offset+pd->rx_pkt_length);
        }
#endif
        t_u8 *ip=(t_u8 *)pd+pd->rx_pkt_offset+30;
        ip[6]=58;
        ip[40]=128;
        ip[41]=0;
        ip[47]=(t_u8)i;
        echo_seal(ip,n-54);
        t_u8 *eth=peer_tx.ethernet;
        __builtin_memcpy(eth,g->peer.remote,6);
        __builtin_memcpy(eth+6,g->peer.local,6);
        eth[12]=0x86; eth[13]=0xdd;
        __builtin_memcpy(eth+14,ip,n-14);
        eth[37]=3; eth[53]=2;
        eth[54]=129;
        echo_seal(eth+14,n-54);

        ++ingress.progressed;
        orchard_host_defer_rx(&adapter);
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked && !adapter.mlan_processing);
        assert(!ingress.detached && ingress.spare==buf && ingress.released==ingress.progressed);
        assert(!adapter.orchard_rx_due && !adapter.orchard_rx_servicing && !adapter.rx_pkts_queued);
        for (unsigned j=0;j<Storage;++j) assert(buf->pbuf[j]==0xdd);
        assert(peer_tx.posted==start+i+1 && peer_tx.maps==maps+i+1 && output_live);
        assert(p->outbox.state==OrchardOutEmpty && card.txbd_pending==1);
        peer_tx.consumer=ring_position(i+1);
        assert(wlan_pcie_send_data_complete(&adapter)==MLAN_STATUS_SUCCESS);
        assert(peer_tx.finished==finished+i+1 && peer_tx.unmaps==peer_tx.maps && !peer_tx.address);
        assert(!output_live && !card.txbd_pending && !adapter.data_sent);
    }
    assert(!card.txbd_wrptr && !card.txbd_rdptr && !locked);
    assert(peer_tx.failed==failed && ingress.released==received+EchoTurns);
    ingress.link=NULL;
    input_probe=NULL;
    adapter.callbacks=saved;
    printf("Peer duplex: %u IPv6 echo replies through RX and TX rings, including rollover. Host only.\n",EchoTurns);
}
