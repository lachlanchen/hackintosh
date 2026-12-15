// SPDX-License-Identifier: GPL-2.0-only
// Run the pinned 8897 ring lifecycle against the staged station DMA callbacks.
#ifdef KERNEL
#error Host test only
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"
#include "mlan_pcie.c"
#include "station_ring.h"

enum {
    Readers = MAX_TXRX_BD + MLAN_MAX_EVT_BD,
    Permanent = 4, // TX, RX, event descriptor tables and command response
    Startup = Permanent + 2 * Readers + 1,
    Capacity = Permanent + Readers + MAX_TXRX_BD + 1
};
static mlan_adapter adapter;
static mlan_pcie_card card;
static struct {
    struct span { t_u8 *buffer; t_u64 address; t_u32 length, direction; } spans[Capacity];
    unsigned step, fail, allocations, mappings, rx, tx, completions;
    int locked, reject;
    unsigned rejected;
} host;

static int refused(void *ctx)
{
    assert(ctx == &adapter);
    return ++host.step == host.fail;
}

static void remember(t_u8 *p, t_u64 addr, t_u32 n, t_u32 dir)
{
    assert(p && n && addr && !(addr & 255) && addr <= 0x100000000ULL - n);
    assert(host.mappings < Capacity);
    for (unsigned i = 0; i < host.mappings; ++i) {
        const struct span *s = &host.spans[i];
        assert(s->buffer != p && (s->address + s->length <= addr || addr + n <= s->address));
    }
    host.spans[host.mappings++] = (struct span){p, addr, n, dir};
}

static void forget(t_u8 *p, t_u64 addr, t_u32 n, t_u32 dir)
{
    for (unsigned i = 0; i < host.mappings; ++i) {
        const struct span *s = &host.spans[i];
        if (s->address != addr) continue;
        assert(s->buffer == p && s->length == n && s->direction == dir);
        host.spans[i] = host.spans[--host.mappings];
        return;
    }
    assert(0 && "release without a successful mapping");
}

static mlan_status coherent(void *ctx, t_u32 n, t_u8 **out, t_u64 *addr)
{
    if (refused(ctx)) return MLAN_STATUS_FAILURE;
    *addr = station_test_alloc(out, n);
    remember(*out, *addr, n, 0);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status drop_coherent(void *ctx, t_u32 n, t_u8 *p, t_u64 addr)
{
    assert(ctx == &adapter);
    forget(p, addr, n, 0);
    station_test_free(p, addr, n);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status map(void *ctx, t_u8 *p, t_u64 *addr, t_u32 n, t_u32 dir)
{
    if (refused(ctx)) return MLAN_STATUS_FAILURE;
    *addr = station_test_map(p, n, dir);
    remember(p, *addr, n, dir);
    if (dir == PCI_DMA_TODEVICE) {
        assert(!__builtin_memcmp(p, station_test_device(*addr, n), n));
        ++host.tx;
    } else {
        assert(dir == PCI_DMA_FROMDEVICE);
        ++host.rx;
    }
    return MLAN_STATUS_SUCCESS;
}

static mlan_status unmap(void *ctx, t_u8 *p, t_u64 addr, t_u32 n, t_u32 dir)
{
    assert(ctx == &adapter);
    forget(p, addr, n, dir);
    assert(station_test_unmap(p, addr, n, dir));
    return MLAN_STATUS_SUCCESS;
}

static mlan_status allocate(void *ctx, t_u32 n, t_u32 flags, t_u8 **out)
{
    (void)flags;
    if (refused(ctx)) return MLAN_STATUS_FAILURE;
    assert(n);
    *out = calloc(1, n);
    assert(*out);
    ++host.allocations;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status release(void *ctx, t_u8 *p)
{
    assert(ctx == &adapter && p && host.allocations);
    --host.allocations;
    free(p);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status packet(void *ctx, t_u32 n, mlan_buffer **out)
{
    t_u8 *data = NULL;
    if (allocate(ctx, sizeof(mlan_buffer) + n, 0, &data)) return MLAN_STATUS_FAILURE;
    *out = (mlan_buffer *)data;
    (*out)->pbuf = (t_u8 *)(*out + 1);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status drop_packet(void *ctx, mlan_buffer *p)
{
    for (unsigned i = 0; i < host.mappings; ++i)
        assert(host.spans[i].buffer != p->pbuf + p->data_offset);
    return release(ctx, (t_u8 *)p);
}

static void *fill(void *ctx, void *p, t_u8 v, t_u32 n)
{
    assert(ctx == &adapter);
    return __builtin_memset(p, v, n);
}

static void store16(void *p, t_u16 v)
{
    __builtin_memcpy(p, &v, sizeof(v));
}

static mlan_status lock(void *ctx, void *obj)
{
    assert(ctx == &adapter && obj == &card && !host.locked);
    host.locked = 1;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status unlock(void *ctx, void *obj)
{
    assert(ctx == &adapter && obj == &card && host.locked);
    host.locked = 0;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status publish(void *ctx, t_u32 reg, t_u32 value)
{
    assert(ctx == &adapter && reg == card.reg->reg_txbd_wrptr && host.locked);
    assert(value == ((card.txbd_wrptr << TXBD_RW_PTR_START) | card.rxbd_wrptr));
    if (host.reject) {
        ++host.rejected;
        return MLAN_STATUS_FAILURE;
    }
    return MLAN_STATUS_SUCCESS;
}

mlan_status wlan_write_data_complete(mlan_adapter *a, mlan_buffer *p, mlan_status status)
{
    assert(a == &adapter && p && status == MLAN_STATUS_FAILURE);
    ++host.completions;
    return drop_packet(a, p);
}

static void setup(unsigned failure)
{
    __builtin_memset(&host, 0, sizeof(host));
    __builtin_memset(&adapter, 0, sizeof(adapter));
    __builtin_memset(&card, 0, sizeof(card));
    host.fail = failure;
    adapter.pmoal_handle = &adapter;
    adapter.card_type = CARD_TYPE_PCIE8897;
    adapter.pcard_pcie = &card;
    adapter.pcard_info = &mlan_card_info_pcie8897;
    adapter.rx_buf_size = MLAN_RX_DATA_BUF_SIZE_4K;
    adapter.pmlan_pcie_lock = &card;
    card.reg = &mlan_reg_pcie8897;
    card.txrx_bd_size = MAX_TXRX_BD;
    mlan_callbacks *cb = &adapter.callbacks;
    cb->moal_malloc_consistent = coherent;
    cb->moal_mfree_consistent = drop_coherent;
    cb->moal_malloc = allocate;
    cb->moal_mfree = release;
    cb->moal_alloc_mlan_buffer = packet;
    cb->moal_free_mlan_buffer = drop_packet;
    cb->moal_map_memory = map;
    cb->moal_unmap_memory = unmap;
    cb->moal_memset = fill;
    cb->moal_spin_lock = lock;
    cb->moal_spin_unlock = unlock;
    cb->moal_unaligned_access.moal_write_u16 = store16;
    cb->moal_write_reg = publish;
}

static void validate(void)
{
    assert(host.step == Startup && host.allocations == Readers + 1);
    assert(host.mappings == Permanent + Readers && host.rx == Readers);
    assert(card.txbd_ring_size == MAX_TXRX_BD * sizeof(mlan_pcie_data_buf));
    assert(card.rxbd_ring_size == MAX_TXRX_BD * sizeof(mlan_pcie_data_buf));
    assert(card.evtbd_ring_size == MLAN_MAX_EVT_BD * sizeof(mlan_pcie_evt_buf));
    assert(card.cmdrsp_buf && card.cmdrsp_buf->buf_pa);
    assert(card.cmdrsp_buf->data_len == MRVDRV_SIZE_OF_CMD_BUFFER);
    for (unsigned i = 0; i < MAX_TXRX_BD; ++i) {
        const mlan_pcie_data_buf *b = card.rxbd_ring[i];
        assert(b && b->paddr && b->paddr == card.rx_buf_list[i]->buf_pa);
        assert(b->len == adapter.rx_buf_size && b->frag_len == b->len);
        assert(card.txbd_ring[i] && !card.tx_buf_list[i]);
    }
    for (unsigned i = 0; i < MLAN_MAX_EVT_BD; ++i) {
        const mlan_pcie_evt_buf *b = card.evtbd_ring[i];
        assert(b && b->paddr && b->paddr == card.evt_buf_list[i]->buf_pa);
        assert(b->len == MAX_EVENT_SIZE);
    }
}

static void pending(unsigned n)
{
    for (unsigned i = 0; i < n; ++i) {
        mlan_buffer *p = wlan_alloc_mlan_buffer(&adapter, 64 + i * 37, 12, MOAL_ALLOC_MLAN_BUFFER);
        assert(p);
        assert(wlan_pcie_send_data(&adapter, MLAN_TYPE_DATA, p, NULL) == MLAN_STATUS_PENDING);
        const mlan_pcie_data_buf *b = card.txbd_ring[i];
        assert(b->paddr == p->buf_pa && b->len == p->data_len && card.tx_buf_list[i] == p);
    }
    assert(host.tx == n && card.txbd_pending == n && host.mappings == Permanent + Readers + n);
    mlan_buffer *p = wlan_alloc_mlan_buffer(&adapter, 75, 8, MOAL_ALLOC_MLAN_BUFFER);
    assert(p);
    host.reject = 1;
    assert(wlan_pcie_send_data(&adapter, MLAN_TYPE_DATA, p, NULL) == MLAN_STATUS_FAILURE);
    assert(!adapter.data_sent && !host.locked && card.txbd_wrptr == n && card.txbd_pending == n);
    assert(!card.tx_buf_list[n] && !((mlan_pcie_data_buf *)card.txbd_ring[n])->paddr);
    assert(host.mappings == Permanent + Readers + n && host.rejected == 1);
    wlan_free_mlan_buffer(&adapter, p);
}

static void refill(unsigned i)
{
    mlan_buffer *p = card.rx_buf_list[i];
    assert(!unmap(&adapter, p->pbuf + p->data_offset, p->buf_pa,
                  adapter.rx_buf_size, PCI_DMA_FROMDEVICE));
    card.rx_buf_list[i] = NULL;
    wlan_free_mlan_buffer(&adapter, p);
    for (unsigned step = 1; step <= 2; ++step) {
        host.fail = host.step + step;
        assert(wlan_pcie_reattach_pmbuf(&adapter, i, &p) == MLAN_STATUS_FAILURE);
        assert(!p && !card.rx_buf_list[i] && host.mappings == Permanent + Readers - 1);
    }
    assert(wlan_pcie_reattach_pmbuf(&adapter, i, &p) == MLAN_STATUS_SUCCESS);
    assert(p && card.rx_buf_list[i] == p && host.mappings == Permanent + Readers);
    assert(((mlan_pcie_data_buf *)card.rxbd_ring[i])->paddr == p->buf_pa);
}

static void empty(void)
{
    assert(!host.mappings && !host.allocations && !host.locked);
    assert(host.tx == host.completions + host.rejected);
    assert(!card.txbd_ring_vbase && !card.rxbd_ring_vbase && !card.evtbd_ring_vbase);
    assert(!card.cmdrsp_buf && !card.txbd_pending);
    for (unsigned i = 0; i < MAX_TXRX_BD; ++i)
        assert(!card.rx_buf_list[i] && !card.tx_buf_list[i] && !card.txbd_ring[i] && !card.rxbd_ring[i]);
    for (unsigned i = 0; i < MLAN_MAX_EVT_BD; ++i)
        assert(!card.evt_buf_list[i] && !card.evtbd_ring[i]);
}

static void teardown(void)
{
    assert(wlan_free_pcie_ring_buf(&adapter) == MLAN_STATUS_SUCCESS);
    empty();
    assert(wlan_free_pcie_ring_buf(&adapter) == MLAN_STATUS_SUCCESS);
    empty();
    station_test_drained(host.tx, 0, host.rx);
}

int main(void)
{
    for (unsigned i = 0; i < MAX_TXRX_BD; ++i) {
        setup(0);
        assert(wlan_alloc_pcie_ring_buf(&adapter) == MLAN_STATUS_SUCCESS);
        validate();
        refill(i);
        pending(i);
        teardown();
    }
    for (unsigned i = 1; i <= Startup; ++i) {
        setup(i);
        assert(wlan_alloc_pcie_ring_buf(&adapter) == MLAN_STATUS_FAILURE);
        assert(host.step == i);
        empty();
        teardown();
    }
    printf("Station PCIe: %u startup refusals and %u pending queue depths. Host only.\n",
           Startup, MAX_TXRX_BD);
    return 0;
}
