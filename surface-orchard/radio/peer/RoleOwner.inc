// SPDX-License-Identifier: GPL-2.0-only
// The network callback may run after the original init callback has
// returned. Publish only the final result, never a cached address alone.
static void roleFinished(void *value,int observed)
{
    auto *host=static_cast<Context *>(value);
    if (!host || isShuttingDown(host)) return;
    const auto history=orchard_role_history(&host->secondary,host->adapter);
    const bool ok=observed && (history==ORCHARD_ROLE_DISTINCT || history==ORCHARD_ROLE_SHARED);
    if (!ok) orchard_secondary_cancel(&host->secondary);
    const t_u32 status=ok ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE;
    __atomic_store_n(&host->initStatus,status,__ATOMIC_RELEASE);
    __atomic_store_n(&host->initComplete,1U,__ATOMIC_RELEASE);
    if (ok && !isShuttingDown(host)) thread_call_enter(host->networkCall);
}

static mlan_status completionInit(t_void *value,mlan_status status)
{
    auto *host=static_cast<Context *>(value);
    if (!host || isShuttingDown(host)) return MLAN_STATUS_FAILURE;
    if (status!=MLAN_STATUS_SUCCESS || !host->mainCall || !host->networkCall ||
        !orchard_host_secondary_start(&host->secondary,host->adapter,roleFinished)) {
        roleFinished(host,0);
        return MLAN_STATUS_FAILURE;
    }
    thread_call_enter(host->mainCall);
    return MLAN_STATUS_SUCCESS;
}

static bool roleConfirmed(const Context *host,const t_u8 *station=nullptr)
{
    if (!host || isShuttingDown(host) ||
        __atomic_load_n(&host->initComplete,__ATOMIC_ACQUIRE)!=1 ||
        __atomic_load_n(&host->initStatus,__ATOMIC_ACQUIRE)!=MLAN_STATUS_SUCCESS) return false;
    const auto history=orchard_role_history(&host->secondary,host->adapter);
    return (history==ORCHARD_ROLE_DISTINCT || history==ORCHARD_ROLE_SHARED) &&
        (!station || !memcmp(station,host->secondary.original[0],MLAN_MAC_ADDR_LENGTH));
}
