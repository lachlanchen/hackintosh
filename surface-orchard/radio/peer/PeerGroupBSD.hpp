// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerGroups.h"
#include <net/if_dl.h>
#include <sys/socket.h>

// XNU may include both the protocol address and its link-layer record.
// Never synthesize a MAC from a protocol record or follow a caller pointer.
static inline bool orchardGroupAddress(const sockaddr_storage &entry,unsigned index,orchard_groups &out)
{
    const auto n=entry.ss_len;
    const auto bytes=reinterpret_cast<const uint8_t *>(&entry);
    if (!index || n<2 || n>sizeof(entry)) return false;
    if (entry.ss_family==AF_UNSPEC) {
        constexpr unsigned offset=__builtin_offsetof(sockaddr,sa_data);
        return n>=offset+6 && n<=sizeof(sockaddr) && orchard_group_record(&out,bytes+offset);
    }
    if (entry.ss_family!=AF_LINK) return true;
    constexpr unsigned offset=__builtin_offsetof(sockaddr_dl,sdl_data);
    if (n<offset+6) return false;
    sockaddr_dl dl{};
    __builtin_memcpy(&dl,bytes,offset);
    return dl.sdl_alen==6 && !dl.sdl_slen && (!dl.sdl_index || dl.sdl_index==index) &&
        dl.sdl_nlen<IFNAMSIZ && offset+dl.sdl_nlen+6<=n &&
        orchard_group_record(&out,bytes+offset+dl.sdl_nlen);
}

// Called for the port's own ifnet under its lifetime guard. The list
// holds references and is never used on the worker or in a completion.
static inline bool orchardGroupList(ifnet_t fn,unsigned index,orchard_groups &out)
{
    ifmultiaddr_t *list=nullptr;
    if (!fn || !index || ifnet_index(fn)!=index || ifnet_get_multicast_list(fn,&list) || !list)
        return false;
    orchard_groups snapshot{};
    bool ok=true;
    for (unsigned i=0;list[i];++i) {
        sockaddr_storage address{};
        if (i>=OrchardMemberLimit ||
            ifmaddr_address(list[i],reinterpret_cast<sockaddr *>(&address),sizeof(address)) ||
            !orchardGroupAddress(address,index,snapshot)) {
            ok=false;
            break;
        }
    }
    ifnet_free_multicast_list(list);
    if (!ok || ifnet_index(fn)!=index || !orchard_groups_valid(&snapshot)) return false;
    out=snapshot;
    return true;
}
