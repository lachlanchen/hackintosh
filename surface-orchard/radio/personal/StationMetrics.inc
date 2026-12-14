// SPDX-License-Identifier: GPL-2.0-only
// Context is zero-allocated. Do not copy the live structure or rely on
// cross-counter ordering: the workers need no new lock or log messages.
struct StationMetrics {
    enum Counter : unsigned {
        txCalls, txQueued, txCompleted, txFailed, rxCalls, rxDelivered,
        rxWork, rxData, txWork, associations, portReleases, disconnects,
        confirmed, failures, lastFailure, count
    };
    enum Failure : t_u32 {
        noFailure=0, scanFailed=1, // 2..9 are the existing host ioctl phases
        timedOut=10, missing=11, ambiguous=12, changed=13, lookupChanged=14, unexpectedPeer=15
    };
    t_u32 values[count];

    void add(Counter key) { __atomic_fetch_add(&values[key],1U,__ATOMIC_RELAXED); }
    void failed(t_u32 where) {
        __atomic_store_n(&values[lastFailure],where,__ATOMIC_RELAXED);
        add(failures);
    }
    void snapshot(t_u32 (&out)[count+1]) const {
        static_assert(sizeof(out)==64,"Session metrics v1");
        out[0]=1;
        for (unsigned i=0;i<count;++i)
            out[i+1]=__atomic_load_n(&values[i],__ATOMIC_RELAXED);
    }
};
