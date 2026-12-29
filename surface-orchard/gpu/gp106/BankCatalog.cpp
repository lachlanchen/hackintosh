// SPDX-License-Identifier: MIT
#include "BankReference.hpp"

// No independently approved GP106 board image is available. Deliberately
// no runtime enrollment, kernel argument, property or user-client override.
namespace orchard::vbios {
#ifdef ORCHARD_GP106_NESTED
const BankReference nestedCatalog{};
#elif defined(ORCHARD_COLD_SURFACE)
const BankReference surfaceCatalog{};
#else
const BankReference catalog{};
#endif
}
