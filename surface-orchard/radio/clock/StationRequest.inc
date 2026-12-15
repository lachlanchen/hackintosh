// SPDX-License-Identifier: GPL-2.0-only
// Hold the firmware lock only long enough to post work or read the result.
// No waiting for the worker, even on an unsupported firmware response.
bool stationTimebase(Context *host,bool begin,t_u64 *out)
{
    if (!host || !host->mainCall || !host->adapter || isShuttingDown(host)) return false;
    const auto generation=clockGeneration(host);
    if (!begin) {
        if (!out) return false;
        orchard_tsf_status(&host->timebase,generation,out);
        return clockGeneration(host)==generation;
    }
    t_u64 now=0;
    if (out || !generation || bootTimeCallback(host,&now)!=MLAN_STATUS_SUCCESS ||
        clockGeneration(host)!=generation ||
        !orchard_tsf_arm(&host->timebase,generation,now)) return false;
    thread_call_enter(host->mainCall);
    return true;
}
