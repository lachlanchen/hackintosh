// SPDX-License-Identifier: MIT
#include "PmuPort.hpp"
#if defined(KERNEL) && defined(ORCHARD_PMU_HOST)
#include "PmuHost.hpp"
#endif

namespace orchard::pascal::pmu {
template class Port<PhysicalWords>;
#if defined(KERNEL) && defined(ORCHARD_PMU_HOST)
// -fapple-kext keeps the port vtable local to this translation unit.
template class Host<PhysicalWords>;
#endif
}
