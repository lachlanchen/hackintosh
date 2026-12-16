// SPDX-License-Identifier: GPL-2.0-only
// Preserve the four-word station ABI. Only the opt-in extended controller
// can supply storage for the versioned fifth word.
bool stationReceipt(Context *host,bool begin,t_u64 (&out)[5])
{
    if (!host) return false;
    if (begin) return stationTimebase(host,true,nullptr);
    const auto generation=clockGeneration(host);
    if (!stationTimebase(host,false,out)) return false;
    const auto &t=host->timebase;
    const auto state=orchard_tsf_phase(&t);
    out[4]=0x1900000000000000ULL;
    if (out[0] && generation && state>=ORCHARD_TSF_READY && t.generation==generation)
        out[4]|=__atomic_load_n(&t.observations,__ATOMIC_ACQUIRE) & 0x00ffffffffffffffULL;
    return generation==clockGeneration(host);
}
