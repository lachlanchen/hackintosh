// SPDX-License-Identifier: GPL-2.0-only
#pragma once

// Called only under the firmware and connection locks at link publication.
// A failed or incomplete transaction cannot fall back to the boot address.
enum class OrchardStationProof { reject, unchanged, confirmed };

static inline OrchardStationProof orchard_station_snapshot(const StationAddress &s,t_u8 (&out)[6])
{
    static_assert(sizeof(s.expected)==sizeof(out),"Unexpected station address width");
    if (s.state()!=StationAddress::idle) return OrchardStationProof::reject;
    const t_u8 empty[6]={};
    if (!__builtin_memcmp(s.expected,empty,sizeof(out)))
        return !s.setRequest.req_id && !s.getRequest.req_id && !s.setRequest.pbuf && !s.getRequest.pbuf ?
            OrchardStationProof::unchanged : OrchardStationProof::reject;
    if ((s.expected[0]&1) || s.setRequest.buf_len_needed || s.getRequest.buf_len_needed ||
        !s.matches(true) || !s.matches(false)) return OrchardStationProof::reject;
    __builtin_memcpy(out,s.expected,sizeof(out));
    return OrchardStationProof::confirmed;
}
