// SPDX-License-Identifier: MIT
#include "PmuPort.hpp"
#if defined(KERNEL) && defined(ORCHARD_COLD_JOB) && (!defined(ORCHARD_NESTED_PORT) || defined(ORCHARD_NESTED_COPY))
#include "ColdJob.hpp"
template class orchard::pascal::copy::ColdJob<orchard::pascal::pmu::PhysicalWords>;
#endif
#if defined(KERNEL) && defined(ORCHARD_PMU_HOST)
#include "PmuHost.hpp"
#elif defined(KERNEL) && defined(ORCHARD_PMU_DECODE)
#include "PmuDecode.hpp"
#elif defined(KERNEL) && defined(ORCHARD_PMU_POLL)
#include "PmuPoll.hpp"
#endif

namespace orchard::pascal::pmu {
template class Port<PhysicalWords>;
#if defined(KERNEL) && defined(ORCHARD_PMU_HOST)
// -fapple-kext keeps the port vtable local to this translation unit.
template class Host<PhysicalWords>;
#elif defined(KERNEL) && defined(ORCHARD_PMU_POLL)
template class Poll<PhysicalWords>;
#ifdef ORCHARD_PMU_DECODE
template class Decode<PhysicalWords>;
#endif
#endif
}
