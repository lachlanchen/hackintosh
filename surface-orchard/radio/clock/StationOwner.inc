// SPDX-License-Identifier: GPL-2.0-only
// Included after the host context and continuous clock callback. The
// MLAN owner may call this inside a spin lock. No allocation or PCI I/O.
static t_u32 clockGeneration(Context *host)
{
    const auto epoch=__atomic_load_n(&host->linkGeneration,__ATOMIC_ACQUIRE);
    return !isShuttingDown(host) && __atomic_load_n(&host->initComplete,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&host->associated,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&host->authorized,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&host->published,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&host->leavePending,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&host->linkGeneration,__ATOMIC_ACQUIRE)==epoch ? epoch : 0;
}

static t_void *clockOwner(t_void *value,t_u32 *generation)
{
    auto *host=static_cast<Context *>(value);
    if (!host || !generation) return nullptr;
    auto &trial=host->timebase;
    const auto state=orchard_tsf_phase(&trial);
    if (state<ORCHARD_TSF_READY || state>=ORCHARD_TSF_FAILED) return nullptr;
    *generation=clockGeneration(host);
    return &trial;
}

static bool clockCompletion(Context *host,const mlan_ioctl_req *r,mlan_status status)
{
    auto &trial=host->timebase;
    if (r!=&trial.io[0].request && r!=&trial.io[1].request) return false;
    t_u64 now=0;
    if (bootTimeCallback(host,&now)!=MLAN_STATUS_SUCCESS) now=0;
    return orchard_tsf_complete(&trial,r,status,clockGeneration(host),now);
}
