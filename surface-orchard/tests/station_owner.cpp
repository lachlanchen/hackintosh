#include "StationOwnership.hpp"
#ifdef ORCHARD_SELECTION
#include "StationSelection.hpp"
#endif
#include <cassert>
#include <cstdio>
#include <initializer_list>

struct Client;
struct Endpoint {
    const int *flag=nullptr;
    Client *current=nullptr;
    bool inactive=false, lost=false;
    bool isOpen(Client *owner=nullptr) const { return current && (!owner || current==owner); }
    bool isInactive() const { return inactive; }
    const int *getProperty(const char *) {
        const auto value=flag;
        if (lost) flag=nullptr;
        return value;
    }
};

struct Client {
    Endpoint *provider;
    const int *flag;
    bool inactive=false;
    bool isInactive() const { return inactive; }
    Endpoint *getProvider() const { return provider; }
    const int *getProperty(const char *) const { return flag; }
};

int main() {
#ifdef ORCHARD_SELECTION
    for (unsigned f=0; f<32; ++f) {
        const bool mapped=f&1, held=f&2, absent=f&4, zero=f&8, selected=f&16;
        const bool valid=f==8 || f==9 || f==11 || f==5 || f==7 || f==19;
        assert(orchard::fusion::stationSelection(mapped,held,absent,zero,selected)==valid);
    }
#endif
    int yes=1,no=0;
    Endpoint pci,other;
    Client station{&pci,&yes},stranger{&pci,&yes};
    auto valid=[&](Client *owner) { return orchard::fusion::mapperOwner(pci,owner,&yes); };
    for (const auto flag:{static_cast<int *>(nullptr),&no,&yes}) {
        for (auto opened:{static_cast<Client *>(nullptr),&stranger,&station}) {
            pci.flag=flag;
            pci.current=opened;
            assert(valid(nullptr)==(!flag && !opened));
            assert(valid(&station)==(flag==&yes && opened==&station));
        }
    }
    station.provider=&other;
    assert(!valid(&station));
    station.provider=&pci;
    station.inactive=true;
    assert(!valid(&station));
    station.inactive=false;
    station.flag=&no;
    assert(!valid(&station));
    station.flag=&yes;
    pci.inactive=true;
    assert(!valid(&station));
    pci.inactive=false;
    pci.lost=true;
    assert(!valid(&station));
    pci.current=nullptr;
    assert(valid(nullptr));
    std::puts("Station: closed/open mapper flag, actual owner, provider and state transitions passed.");
}
