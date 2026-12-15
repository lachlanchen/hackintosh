// SPDX-License-Identifier: GPL-2.0-only
// An independent host for the 8897 event ring. The CPU starts with poison,
// and only the I/O buffer receives the synthetic event from the fake device.
enum { EventBytes=MAX_EVENT_SIZE+DMA_ALIGNMENT+MLAN_RX_HEADER_LEN };
static struct {
    mlan_buffer buffers[MLAN_MAX_EVT_BD];
    t_u8 memory[MLAN_MAX_EVT_BD][EventBytes] __attribute__((aligned(DMA_ALIGNMENT)));
    unsigned allocated,freed,ready,posted,done;
} ev;

static t_u32 event_position(unsigned n)
{
    return n%MLAN_MAX_EVT_BD | ((n/MLAN_MAX_EVT_BD)&1 ? EVT_RW_PTR_ROLLOVER_IND : 0);
}

static mlan_status event_ring_alloc(void *ctx,t_u32 n,t_u8 **p,t_u64 *token)
{
    assert(ctx==&adapter && n==MLAN_MAX_EVT_BD*sizeof(mlan_pcie_evt_buf));
    *token=station_test_alloc(p,n);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status event_ring_free(void *ctx,t_u32 n,t_u8 *p,t_u64 token)
{
    assert(ctx==&adapter && n==MLAN_MAX_EVT_BD*sizeof(mlan_pcie_evt_buf));
    for (unsigned i=0;i<n;++i) assert(!p[i]);
    station_test_free(p,token,n);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status event_allocate(void *ctx,t_u32 n,mlan_buffer **packet)
{
    assert(ctx==&adapter && n==EventBytes && ev.allocated<MLAN_MAX_EVT_BD);
    unsigned i=ev.allocated++;
    *packet=&ev.buffers[i];
    **packet=(mlan_buffer){.pbuf=ev.memory[i],.total_pcie_buf_len=n};
    return MLAN_STATUS_SUCCESS;
}

static mlan_status event_release(void *ctx,mlan_buffer *packet)
{
    assert(ctx==&adapter && ev.freed<ev.allocated && packet==&ev.buffers[ev.freed]);
    ++ev.freed;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status event_map(void *ctx,t_u8 *p,t_u64 *token,t_u32 n,t_u32 dir)
{
    assert(ctx==&adapter && n==MAX_EVENT_SIZE && dir==PCI_DMA_FROMDEVICE);
    *token=station_test_map(p,n,dir);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status event_unmap(void *ctx,t_u8 *p,t_u64 token,t_u32 n,t_u32 dir)
{
    assert(ctx==&adapter && n==MAX_EVENT_SIZE && dir==PCI_DMA_FROMDEVICE);
    assert(station_test_unmap(p,token,n,dir));
    return MLAN_STATUS_SUCCESS;
}

static mlan_status event_receive(void *ctx,t_u8 *p,t_u64 token,t_u32 n,t_u32 dir)
{
    assert(ctx==&adapter && n==MAX_EVENT_SIZE && dir==PCI_DMA_FROMDEVICE);
    return station_test_receive(p,token,n,dir) ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE;
}

static mlan_status event_read(void *ctx,t_u32 reg,t_u32 *v)
{
    assert(ctx==&adapter && reg==card.reg->reg_evtbd_rdptr);
    *v=event_position(ev.ready);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status event_write(void *ctx,t_u32 reg,t_u32 v)
{
    assert(ctx==&adapter && !locked);
    if (reg==card.reg->reg_evtbd_wrptr) {
        assert(ev.posted+1==ev.ready && v==event_position(ev.ready+MLAN_MAX_EVT_BD));
        ++ev.posted;
    } else {
        assert(reg==card.reg->reg_cpu_int_event && v==CPU_INTR_EVENT_DONE);
        assert(ev.posted==ev.ready && ev.done+1==ev.ready);
        ++ev.done;
    }
    return MLAN_STATUS_SUCCESS;
}

static t_u32 event_word(const void *p)
{
    t_u32 value;
    __builtin_memcpy(&value,p,sizeof(value));
    return value;
}

static void event_cases(void)
{
    mlan_callbacks *cb=&adapter.callbacks;
    adapter.pmlan_event_lock=&locked;
    cb->moal_malloc_consistent=event_ring_alloc;
    cb->moal_mfree_consistent=event_ring_free;
    cb->moal_alloc_mlan_buffer=event_allocate;
    cb->moal_free_mlan_buffer=event_release;
    cb->moal_map_memory=event_map;
    cb->moal_unmap_memory=event_unmap;
    cb->orchard_receive=event_receive;
    cb->moal_read_reg=event_read;
    cb->moal_write_reg=event_write;
    cb->moal_unaligned_access.moal_read_u32=event_word;
    assert(!adapter.event_received && !adapter.event_cause && !adapter.pmlan_buffer_event);
    assert(wlan_pcie_create_evtbd_ring(&adapter)==MLAN_STATUS_SUCCESS);
    assert(ev.allocated==MLAN_MAX_EVT_BD);
    for (unsigned i=0;i<256;++i) {
        const unsigned slot=i%MLAN_MAX_EVT_BD;
        mlan_buffer *p=card.evt_buf_list[slot];
        const mlan_pcie_evt_buf *d=card.evtbd_ring[slot];
        assert(p==&ev.buffers[slot] && p->data_len==MAX_EVENT_SIZE);
        assert(d->paddr==p->buf_pa && d->len==MAX_EVENT_SIZE && !d->flags);
        const unsigned offset=p->data_offset;
        const t_u32 tag=0x10000u+i;
        const unsigned n=1+(i%64);
        t_u8 *device=station_test_device(d->paddr,d->len);
        __builtin_memset(p->pbuf+offset,0xcc,MAX_EVENT_SIZE);
        __builtin_memset(adapter.event_body,0xee,sizeof(adapter.event_body));
        store16(device,MLAN_EVENT_HEADER_LEN+n);
        store16(device+2,MLAN_TYPE_EVENT);
        __builtin_memcpy(device+PCIE_INTF_HEADER_LEN,&tag,sizeof(tag));
        __builtin_memset(device+MLAN_EVENT_HEADER_LEN,i,n);
        ++ev.ready;
        for (unsigned fault=0;fault<4;++fault) {
            if (!fault) cb->orchard_receive=NULL;
            else station_test_refuse_rx(fault-1);
            assert(wlan_pcie_process_event_ready(&adapter)==MLAN_STATUS_FAILURE);
            cb->orchard_receive=event_receive;
            assert(!locked && !adapter.pmlan_buffer_event && !adapter.event_received && !adapter.event_cause);
            assert(card.evt_buf_list[slot]==p && p->data_offset==offset && p->data_len==MAX_EVENT_SIZE);
            assert(d->paddr==p->buf_pa && d->len==MAX_EVENT_SIZE && !d->flags);
            assert(card.evtbd_rdptr==event_position(i) && ev.posted==i && ev.done==i);
            assert(card.evtbd_wrptr==event_position(i+MLAN_MAX_EVT_BD));
            assert(adapter.event_body[0]==0xee && p->pbuf[offset]==0xcc);
        }
        wlan_pcie_process_event(&adapter);
        assert(!locked && adapter.event_received && adapter.event_cause==tag);
        assert(adapter.pmlan_buffer_event==p && !card.evt_buf_list[slot] && !d->paddr && !d->len);
        assert(p->data_len==sizeof(tag)+n && p->data_offset==offset+PCIE_INTF_HEADER_LEN);
        assert(card.evtbd_rdptr==event_position(i+1) && ev.posted==i && ev.done==i);
        for (unsigned j=0;j<n;++j) assert(adapter.event_body[j]==i);
        assert(adapter.event_body[n]==0xee);
        adapter.event_received=MFALSE;
        assert(wlan_pcie_event_complete(&adapter,p,MLAN_STATUS_SUCCESS)==MLAN_STATUS_SUCCESS);
        assert(!locked && !adapter.pmlan_buffer_event && !adapter.event_cause && !adapter.event_received);
        assert(card.evt_buf_list[slot]==p && p->data_offset==offset && d->paddr==p->buf_pa);
        assert(ev.posted==i+1 && ev.done==i+1);
    }
    wlan_pcie_delete_evtbd_ring(&adapter);
    assert(ev.freed==ev.allocated && !card.evtbd_ring_vbase && !card.evtbd_ring_pbase);
    station_test_drained(0,ev.ready,MLAN_MAX_EVT_BD);
    puts("Station events: 1024 refusals, 256 receipts and reposts, 32 wraps, complete teardown.");
}
