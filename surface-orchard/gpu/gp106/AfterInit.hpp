// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_PMU_POST) && !defined(ORCHARD_COPY_CARD)
#error "Private initialization and copy builds only"
#endif
#include "EngineInventory.hpp"
#include "../../fusion/DomainLease.hpp"
class IOMapper;

namespace orchard::pascal::frame {
// Shared by two otherwise different private builds. Keep the same power
// epoch and held mapper through both. Never publish this kernel record.
// It can veto an independent scheduler grant, not create one.
struct AfterInit {
    const DomainLease<IOMapper> *domain;
    uint64_t service,endpoint,generation,ordinal,parkedNs;
    uint32_t base,boot0,sizeWord,posted,mc,pb;
    uint32_t devices[top::entries];
};
static_assert(sizeof(AfterInit)==328 && __builtin_offsetof(AfterInit,devices)==72);
}
