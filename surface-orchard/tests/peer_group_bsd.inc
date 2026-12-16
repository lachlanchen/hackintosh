// SPDX-License-Identifier: GPL-2.0-only
#include <sys/socket.h>
#include <net/if_dl.h>
#include "PeerGroups.h"

using ifmultiaddr_t=sockaddr_storage *;
static struct {
    sockaddr_storage storage[OrchardMemberLimit+1];
    ifmultiaddr_t list[OrchardMemberLimit+2];
    unsigned reads,releases,fail;
    bool active;
    ifnet_t fn;
} memberships;

static int ifnet_get_multicast_list(ifnet_t fn,ifmultiaddr_t **out)
{
    assert(fn && !memberships.active && out && !*out);
    if (memberships.fail==1) return ENOMEM;
    memberships.fn=fn;
    memberships.active=true;
    *out=memberships.list;
    return 0;
}

static int ifmaddr_address(ifmultiaddr_t m,sockaddr *value,unsigned n)
{
    assert(m && memberships.active && n==sizeof(*m));
    ++memberships.reads;
    if (memberships.fail==2) return EINVAL;
    memcpy(value,m,n);
    return 0;
}

static void ifnet_free_multicast_list(ifmultiaddr_t *list)
{
    assert(list==memberships.list && memberships.active);
    if (memberships.fail==3) ++memberships.fn->index;
    memberships.active=false;
    ++memberships.releases;
}

#include "PeerGroupBSD.hpp"

static void member(unsigned i,unsigned name,unsigned index,unsigned last)
{
    assert(name<IFNAMSIZ && i<=OrchardMemberLimit);
    sockaddr_dl dl{};
    constexpr unsigned offset=__builtin_offsetof(sockaddr_dl,sdl_data);
    dl.sdl_len=offset+name+6;
    dl.sdl_family=AF_LINK;
    dl.sdl_index=index;
    dl.sdl_nlen=name;
    dl.sdl_alen=6;
    auto &record=memberships.storage[i];
    record={};
    memcpy(&record,&dl,offset);
    auto *v=reinterpret_cast<uint8_t *>(&record)+offset+name;
    v[0]=v[1]=0x33; v[5]=uint8_t(last);
    memberships.list[i]=&record;
}

static void check_group_list()
{
    Ifnet fn;
    orchard_groups result{};
    memberships={};
    assert(orchardGroupList(&fn,2,result) && !result.count && memberships.releases==1);
    for (unsigned n=0;n<IFNAMSIZ;++n) {
        member(0,n,n&1 ? 2 : 0,251);
        member(1,n,2,1);
        member(2,n,0,251);
        assert(orchardGroupList(&fn,2,result) && result.count==2 &&
               result.mac[0][5]==1 && result.mac[1][5]==251);
    }
    sockaddr raw{};
    raw.sa_len=sizeof(raw);
    raw.sa_family=AF_UNSPEC;
    raw.sa_data[0]=raw.sa_data[1]=0x33; raw.sa_data[5]=3;
    memcpy(&memberships.storage[0],&raw,sizeof(raw));
    memberships.storage[2].ss_family=AF_INET6;
    assert(orchardGroupList(&fn,2,result) && result.count==2 && result.mac[1][5]==3);
    for (unsigned i=0;i<14;++i) {
        fn.index=2;
        memberships={};
        member(0,5,2,11);
        const auto saved=result;
        auto &record=memberships.storage[0];
        auto *bytes=reinterpret_cast<uint8_t *>(&record);
        switch (i) {
        case 0: case 1: case 2: memberships.fail=i+1; break;
        case 3: member(0,5,1,11); break;
        case 4: record.ss_len=0; break;
        case 5: --record.ss_len; break;
        case 6: record.ss_len=255; break;
        case 7: bytes[5]=255; break;
        case 8: bytes[6]=7; break;
        case 9: bytes[7]=1; break;
        case 10: bytes[13]=2; break;
        case 11: record.ss_len=7; record.ss_family=AF_UNSPEC; break;
        case 12: for (unsigned j=0;j<=OrchardGroupLimit;++j) member(j,0,2,j); break;
        case 13: for (unsigned j=0;j<=OrchardMemberLimit;++j) member(j,0,2,1); break;
        }
        assert(!orchardGroupList(&fn,2,result) && !memberships.active &&
               memberships.releases==(i!=0) && !memcmp(&saved,&result,sizeof(result)));
    }
    memberships={};
    puts("Peer list: empty, named, indexed, duplicate and protocol memberships; 14 rejected snapshots.");
}
