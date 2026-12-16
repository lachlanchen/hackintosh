// SPDX-License-Identifier: GPL-2.0-only
// Use the paired worker and the projected interval in peer_prediction.inc.
#include "PeerEgress.h"
extern void peer_handoff_output(t_u64,const t_u8 *,unsigned);
static t_u8 output_storage[4096] __attribute__((aligned(DMA_ALIGNMENT)));
static unsigned output_live,output_fault,output_released;

static mlan_status output_allocate(t_void *owner,t_u32 size,t_u32 kind,t_u8 **outp)
{
    assert(owner==adapter.pmoal_handle && kind==MLAN_MEM_DEF && !output_live && outp &&
           size<=sizeof(output_storage) && adapter.mlan_processing==MTRUE && !locked);
    if (output_fault==1) return MLAN_STATUS_FAILURE;
    __builtin_memset(output_storage,0xa5,sizeof(output_storage));
    *outp=output_storage;
    output_live=1;
    if (output_fault==2) orchard_aw_withdraw(&adapter.orchard_aw);
    if (output_fault==3) adapter.scan_processing=MTRUE;
    if (output_fault==4) ++adapter.orchard_aw.policy;
    if (output_fault==5) ++adapter.orchard_aw.local.revision;
    if (output_fault==6) ++station.curr_addr[5];
    if (output_fault==7) ++adapter.orchard_aw.remote.peer.remote[5];
    return MLAN_STATUS_SUCCESS;
}

static mlan_status output_free(t_void *owner,t_u8 *ptr)
{
    assert(owner==adapter.pmoal_handle && ptr==output_storage && output_live && !locked);
    output_live=0;
    ++output_released;
    return MLAN_STATUS_SUCCESS;
}

static void check_egress(orchard_probe *p,const orchard_aw_grant *g)
{
    const mlan_callbacks saved=adapter.callbacks;
    const orchard_aw_state active=adapter.orchard_aw;
    const t_u8 address=station.curr_addr[5];
    adapter.callbacks.moal_malloc=output_allocate;
    adapter.callbacks.moal_mfree=output_free;
    for (output_fault=0;output_fault<11;++output_fault) {
        const unsigned n=output_fault==10 ? OrchardOutMax : OrchardOutMin;
        t_u8 eth[OrchardOutMax]={0};
        __builtin_memcpy(eth,g->peer.remote,6);
        __builtin_memcpy(eth+6,g->peer.local,6);
        eth[12]=0x86; eth[13]=0xdd;
        eth[14]=output_fault==8 ? 0x40 : 0x60;
        eth[18]=(n-54)>>8; eth[19]=(t_u8)(n-54);
        eth[20]=59; eth[21]=255;
        eth[22]=eth[38]=0xfe; eth[23]=eth[39]=0x80;
        eth[37]=1; eth[53]=2;
        if (output_fault==9) ++eth[5];
        const unsigned before=output_released;
        const t_u16 sequence=p->out_sequence;
        peer_handoff_output(now,eth,n);
        assert(!orchard_worker_packet(&adapter) && p->outbox.state==OrchardOutReady);
        adapter.mlan_processing=MTRUE;
        orchard_tx_packet *packet=orchard_worker_packet(&adapter);
        assert(!orchard_worker_packet(&adapter) && p->outbox.state==OrchardOutEmpty);
        if (!output_fault || output_fault==10) {
            assert(packet && output_live && packet->port==1 && packet->packet.bss_index==1 &&
                   packet->sequence==sequence && p->out_sequence==sequence+1 && packet->length==n+16 &&
                   packet->base==(t_u8 *)packet->packet.pbuf && !((t_ptr)packet->base%DMA_ALIGNMENT));
            const t_u8 *wire=packet->base+packet->offset;
            assert(!__builtin_memcmp(wire,eth,12) && !__builtin_memcmp(wire+30,eth+14,n-14) &&
                   orchard_peer_ready(&adapter,packet));
            assert(output_free(adapter.pmoal_handle,(t_u8 *)packet)==MLAN_STATUS_SUCCESS);
        } else assert(!packet && p->out_sequence==sequence);
        assert(!output_live && output_released==before+(output_fault!=1));
        for (unsigned j=0;j<sizeof(p->outbox.frame.bytes);++j) assert(!p->outbox.frame.bytes[j]);
        adapter.orchard_aw=active;
        adapter.scan_processing=MFALSE;
        station.curr_addr[5]=address;
        adapter.mlan_processing=MFALSE;
        predict_main();
        assert(p->publication.state==OrchardReplyReady);
    }
    adapter.callbacks=saved;
    puts("Peer egress: two secondary-role packets, nine interrupted or invalid handoffs, no hardware TX.");
}
