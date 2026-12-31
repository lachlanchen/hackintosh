// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerWorker.h"
#ifndef ORCHARD_TX_RECEIPT
#error "Use the PCIe receipt build"
#endif

enum { OrchardPairInvalid, OrchardPairWaiting, OrchardPairDone };

#ifdef ORCHARD_TX_RECEIPT_TURNS
enum { OrchardReceiptDeferrals=3 };

// Only the existing main turn may retain the second copy. TX completion
// supplies its own wake; an unchanged pending descriptor grants no send.
static __attribute__((noinline)) int orchard_receipt_defer(orchard_outbox *q,int receipt)
{
    if (receipt!=OrchardPairWaiting || q->deferred>=OrchardReceiptDeferrals ||
        q->frame.followed!=1+q->deferred) return 0;
    ++q->deferred;
    return 1;
}
#endif

/* TX completion runs separately and can free the first buffer before the
 * publisher gets here. Observe only scalar receipts and ring counters under
 * the PCIe lock. Never consult tx_buf_list or wait for progress. */
static __attribute__((noinline,unused)) int orchard_pair_status(
    mlan_adapter *a,const orchard_outbox *q)
{
    const mlan_pcie_card *c=a->pcard_pcie;
    if (!q->pair_id || a->orchard_tx_issued!=q->pair_id || !q->frame.after_tx ||
        q->mapped!=1 ||
#ifdef ORCHARD_TX_RECEIPT_TURNS
        q->deferred>OrchardReceiptDeferrals ||
#else
        q->deferred>1 ||
#endif
        a->mlan_processing!=MTRUE || a->card_type!=CARD_TYPE_PCIE8897 ||
        !c || !c->reg || c->reg->use_adma || c->txrx_bd_size!=MAX_TXRX_BD ||
        !a->pmlan_pcie_lock || !a->callbacks.moal_spin_lock || !a->callbacks.moal_spin_unlock)
        return OrchardPairInvalid;
    const t_u32 rd=q->producer, mask=MAX_TXRX_BD-1, roll=c->reg->txrx_rw_ptr_rollover_ind;
    const t_u32 next=(rd&mask)==mask ? ((rd&roll)^roll) : rd+1;
    if (!roll || (roll&(roll-1)) || (roll&mask) || (rd&~(mask|roll)) ||
        next+1!=q->frame.after_tx) return OrchardPairInvalid;
    if (a->callbacks.moal_spin_lock(a->pmoal_handle,a->pmlan_pcie_lock)!=MLAN_STATUS_SUCCESS)
        return OrchardPairInvalid;
    int result=OrchardPairInvalid;
    if (a->orchard_tx_posted==q->pair_id && !c->txbd_flush && c->txbd_wrptr==next) {
        // MLAN advances rdptr and retires the pending count in two
        // separate critical sections. Neither observation is a receipt.
        if (c->txbd_pending==1 && !a->orchard_tx_completed &&
            (c->txbd_rdptr==rd || c->txbd_rdptr==next))
            result=OrchardPairWaiting;
        if (!c->txbd_pending && c->txbd_rdptr==next && a->orchard_tx_completed==q->pair_id)
            result=OrchardPairDone;
    }
    if (a->callbacks.moal_spin_unlock(a->pmoal_handle,a->pmlan_pcie_lock)!=MLAN_STATUS_SUCCESS)
        return OrchardPairInvalid;
    return result;
}
