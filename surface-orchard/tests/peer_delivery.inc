// SPDX-License-Identifier: GPL-2.0-only
// RX_DATA from the PCIe ring through the serialized MLAN worker and the
// controller fixture. The release callback poisons the original storage.
extern int peer_handoff_input(t_u64,unsigned,const orchard_peer_registration *,
                              const orchard_peer_frame_copy *,int (*)(void *),void *,void (*)(void));
static unsigned input_case,input_visits,input_passed;
static orchard_probe *input_probe;

static void delivery_interrupt(void)
{
    assert(input_probe->receiving);
    if (input_case==10) orchard_aw_withdraw(&adapter.orchard_aw);
    if (input_case==11) adapter.scan_processing=MTRUE;
    if (input_case==12) ++input_probe->prediction.target.grant.slot.end_ns;
    if (input_case==13) ++input_probe->publication.serial;
    if (input_case==20) assert(orchard_group_notice(&input_probe->groups.queue));
}

static int delivery_sink(void *ctx,const orchard_peer_registration *first,
                         const orchard_peer_frame_copy *f,int (*current)(void *),void *arg)
{
    assert(ctx==&adapter && !locked && input_probe && input_probe->receiving && current(arg));
    assert(f->count==(input_case==15 ? OrchardInMax : input_case==22 ? peer_tx.count : OrchardOutMin)
           && f->bytes[14]==0x60);
    assert(!orchard_host_delivery(input_probe,ctx,ctx,ingress.detached,delivery_sink));
    if (input_case!=22) ++input_visits;
    const int rc=peer_handoff_input(now,input_case,first,f,current,arg,delivery_interrupt);
    adapter.scan_processing=MFALSE;
    if (input_case==12) --input_probe->prediction.target.grant.slot.end_ns;
    if (input_case==22) assert(rc);
    else input_passed+=rc;
    return rc;
}

static mlan_status delivery_callback(void *ctx,mlan_buffer *packet)
{
    assert(ctx==&adapter && packet==ingress.detached && packet->bss_index==1 && !locked);
    assert(adapter.mlan_processing && adapter.orchard_rx_servicing && adapter.mlan_rx_processing);
    const int rc=orchard_host_delivery(input_probe,ctx,ctx,packet,delivery_sink);
    assert(!input_probe->receiving);
    const t_u8 *bytes=(const t_u8 *)&input_probe->incoming;
    for (unsigned i=0;i<sizeof(input_probe->incoming);++i) assert(!bytes[i]);
    return rc ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE;
}

static void check_delivery(orchard_probe *p,const orchard_aw_grant *g)
{
    const mlan_callbacks saved=adapter.callbacks;
    adapter.callbacks.moal_map_memory=rx_map;
    adapter.callbacks.moal_write_reg=rx_write;
    adapter.callbacks.moal_recv_packet=delivery_callback;
    adapter.pmlan_rx_lock=&locked;
    adapter.priv[1]->rx_pkt_info=1;
    adapter.priv[1]->ops.process_rx_packet=wlan_ops_sta_process_rx_packet;
    ingress.link=&g->peer;
    input_probe=p;
    for (input_case=0;input_case<22;++input_case) {
        assert(p->publication.state==OrchardReplyReady && !ingress.detached && !adapter.rx_pkts_queued);
        mlan_buffer *packet=fill_arrival(input_case==15 ? OrchardInPayloadMax : 0);
        const unsigned before=input_visits;
        if (input_case>=16) {
            // Exercise the multicast address, not an mDNS application payload.
            RxPD *pd=(RxPD *)(rx_device_bytes(packet)+PCIE_INTF_HEADER_LEN);
            t_u8 *frame=(t_u8 *)pd+pd->rx_pkt_offset;
            __builtin_memcpy(frame,group_mdns,6);
            if (input_case==19) frame[5]=1; // no membership
            t_u8 *ip=frame+30;
            ip[24]=0xff; ip[25]=2; ip[39]=frame[5];
        }
        ++ingress.progressed;
        orchard_host_defer_rx(&adapter);
        orchard_host_defer_rx(&adapter); /* two notifications, one PCIe completion */
        assert(adapter.orchard_rx_due==1 && !adapter.orchard_rx_servicing);
        predict_main();
        assert(!adapter.orchard_rx_due && !adapter.orchard_rx_servicing);
        assert(input_visits==before+(input_case!=19 && input_case!=21) &&
               ingress.released==ingress.progressed &&
               !ingress.detached && !adapter.rx_pkts_queued && ingress.spare==packet);
        for (unsigned i=0;i<Storage;++i) assert(packet->pbuf[i]==0xdd);
    }
    input_probe=NULL;
    ingress.link=NULL;
    adapter.callbacks=saved;
    assert(input_passed==3 && input_visits==20);
    puts("Peer input: 22 PCIe receipts, 2 unicast and 1 multicast handoffs, 19 refusals. No real ifnet.");
}

#ifdef ORCHARD_PEER_PASS
#include "peer_duplex.inc"
#endif
