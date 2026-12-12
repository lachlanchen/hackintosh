// SPDX-License-Identifier: GPL-2.0-only
// Run the actual MLAN per-BSS init, priority-list and free paths. Stub only
// callbacks, regulatory defaults and teardown of unpopulated data queues.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"
#include "PeerLifetime.h"

static mlan_adapter adapter;
static mlan_private station, peer;
static unsigned allocated, cleaned, fail, locked;

static mlan_status reserve(t_void *ctx, t_u32 size, t_u32 flags, t_u8 **out)
{
    assert(ctx == &adapter && size == sizeof(mlan_bssprio_node) && flags == MLAN_MEM_DEF);
    if (fail) return MLAN_STATUS_FAILURE;
    *out = calloc(1, size);
    assert(*out && ++allocated <= 2);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status release(t_void *ctx, t_u8 *node)
{
    assert(ctx == &adapter && allocated && node);
    --allocated;
    free(node);
    return MLAN_STATUS_SUCCESS;
}

static t_void *fill(t_void *ctx, t_void *dst, t_u8 byte, t_u32 n)
{
    assert(ctx == &adapter);
    return __builtin_memset(dst,byte,n);
}

static t_void *copy(t_void *ctx, t_void *dst, const t_void *src, t_u32 n)
{
    assert(ctx == &adapter);
    return __builtin_memcpy(dst,src,n);
}

static t_void *bounded(t_void *ctx, t_void *dst, const t_void *src, t_u32 n, t_u32 limit)
{
    assert(n <= limit);
    return copy(ctx,dst,src,n);
}

static mlan_status lock(t_void *ctx, t_void *unused)
{
    assert(ctx == &adapter && !locked);
    locked = 1;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status unlock(t_void *ctx, t_void *unused)
{
    assert(ctx == &adapter && locked);
    locked = 0;
    return MLAN_STATUS_SUCCESS;
}

static void closed(mlan_private *p)
{
    assert(p == &station || p == &peer);
    assert(!(orchard_epoch(&adapter,p->bss_index) & 1));
}
void wlan_11d_priv_init(mlan_private *p) { closed(p); }
void wlan_11h_priv_init(mlan_private *p) { closed(p); }
void wlan_clean_txrx(mlan_private *p) { closed(p); ++cleaned; }
void wlan_delete_station_list(mlan_private *p) { closed(p); }
void wlan_free_curr_bcn(mlan_private *p) { closed(p); }

int main(void)
{
    adapter.pmoal_handle = &adapter;
    adapter.callbacks = (mlan_callbacks){
        .moal_malloc=reserve, .moal_mfree=release, .moal_memset=fill,
        .moal_memcpy=copy, .moal_memcpy_ext=bounded,
        .moal_spin_lock=lock, .moal_spin_unlock=unlock
    };
    adapter.priv_num = 2;
    adapter.priv[0] = &station;
    adapter.priv[1] = &peer;
    for (unsigned i = 0; i < 2; ++i) {
        util_init_list_head(&adapter,&adapter.bssprio_tbl[i].bssprio_head,MFALSE,NULL);
        mlan_private *p = adapter.priv[i];
        p->adapter = &adapter;
        p->bss_index = i;
        p->bss_type = i ? MLAN_BSS_TYPE_WIFIDIRECT : MLAN_BSS_TYPE_STA;
        p->bss_role = MLAN_BSS_ROLE_STA;
        p->frame_type = MLAN_DATA_FRAME_TYPE_ETH_II;
    }

    t_u64 before[2] = {0}, active[2];
    assert(wlan_init_priv(&peer) == MLAN_STATUS_FAILURE && !allocated);
    for (unsigned i = 0; i < 1024; ++i) {
        assert(wlan_init_priv(&station) == MLAN_STATUS_SUCCESS);
        fail = 1;
        assert(wlan_init_priv(&peer) == MLAN_STATUS_FAILURE && allocated == 1);
        fail = 0;
        orchard_stamp(&adapter, active);
        assert(orchard_current(&adapter,&station,active));
        assert(!orchard_current(&adapter,&peer,active));
        assert(wlan_init_priv(&peer) == MLAN_STATUS_SUCCESS && allocated == 2);
        assert(!orchard_current(&adapter,&peer,active));
        assert(!orchard_current(&adapter,&station,before));
        assert(!orchard_current(&adapter,&peer,before));
        orchard_stamp(&adapter, active);
        assert(orchard_current(&adapter,&peer,active));
        wlan_free_priv(&peer);
        assert(orchard_current(&adapter,&station,active) && allocated == 1);
        assert(!orchard_current(&adapter,&peer,active));
        assert(wlan_init_priv(&peer) == MLAN_STATUS_SUCCESS && allocated == 2);
        assert(!orchard_current(&adapter,&peer,active));
        orchard_stamp(&adapter,before);
        assert(orchard_current(&adapter,&peer,before));
        wlan_free_priv(&station);
        assert(!orchard_current(&adapter,&peer,before) && allocated == 1);
        wlan_free_priv(&peer);
        assert(!allocated && !locked);
    }
    assert(cleaned == 3072);
    // Exhaustion must not wrap a live generation to its initial value.
    adapter.orchard_epoch[0] = (t_u64)-4;
    assert(wlan_init_priv(&station) == MLAN_STATUS_SUCCESS);
    orchard_stamp(&adapter,before);
    assert(orchard_current(&adapter,&station,before));
    wlan_free_priv(&station);
    assert(wlan_init_priv(&station) == MLAN_STATUS_FAILURE);
    assert(!orchard_current(&adapter,&station,before) && !allocated && !locked);
    puts("Passed: 1024 MLAN lifecycle rounds, allocation failures, 3072 frees and epoch exhaustion.");
    return 0;
}
