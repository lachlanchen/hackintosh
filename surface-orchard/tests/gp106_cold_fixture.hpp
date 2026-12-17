// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_COLD_COPY) || defined(KERNEL)
#error "Host cold-copy fixture only"
#endif
#include "../gpu/gp106/ColdTicket.hpp"

struct ColdFixture {
    IOPCIDevice &pci;
    IOService &owner;
    IOMapper &mapper;
    uint64_t &epoch;
    const orchard::DomainLease<IOMapper> &domain;
    orchard::pascal::ColdTicket &ticket;
    const orchard::pascal::frame::RouteEvidence &table;
    bool incomplete=false;
    void (*during)(ColdFixture &)=nullptr;
    IOWorkLoop loop{};
    unsigned opens=0;
    bool revokePower=false;
};
void prepareCold(ColdFixture &);
void coldDispatchTests();
