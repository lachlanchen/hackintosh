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

#ifdef ORCHARD_COLD_JOB
#include "../gpu/gp106/CopyProvider.hpp"
namespace job_fixture {
using namespace orchard::pascal::copy;
enum class Opening { prior, success, badTag, badClock, foreign, already, missingMapper, badBar,
                     rejected, willOpen, dropGrant, replaceMapper, lostPower, resetEpoch, changeMsi,
                     busyDma, invalidated, changeBar, staleDomain, noisy, firstLoss, secondLoss,
                     lateBar, count };
enum class Case { separate, normal, badLength, late, noFifo, changed, revoked, incomplete,
                  wrongRoute, wrongList, wrongReset, earlier, aliases, badEpoch, badTag, wrongLead, wrongMask,
                  changedOwner, noReply, lateReply, postAlias, auditAlias,
                  aliasControl, aliasPayload, replacePayload, willBefore, returnWill,
                  copyWill, slowCheck, duplicateCheck, newOwner, loseDecode, loseLead, loseReturn, loseClose, count };
struct Input {
    Case which;
    Origin origin;
    Allocation allocation;
    HostGrant copy;
    orchard::pascal::route::Assignment route;
    uint64_t &lead,&epoch,&ready,&fifo,&ticket,&reset;
    Memory &memory;
    Readbacks &read;
    const orchard::pascal::frame::RouteEvidence &table;
    uint32_t tag;
    void *context;
    void (*next)(Input &);
    void (*initial)(IOPCIDevice &,uint16_t)=nullptr;
    Opening opening=Opening::prior;
};
void run(Input &);
}
#endif
