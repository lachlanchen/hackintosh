// SPDX-License-Identifier: MIT
// Exactly one private, complete window on stdin. Never link a device or transfer worker.
#include "gp106_saved_window.hpp"
#include <algorithm>
#ifndef ORCHARD_HOST_PREOS
#error "Include the PRE_OS final-word comparison"
#endif

int main() {
    static uint8_t aperture[0x90000];
    const bool complete=std::fread(aperture,1,sizeof(aperture),stdin)==sizeof(aperture) &&
                        std::fgetc(stdin)==EOF && !std::ferror(stdin);
    const int rc=complete ? orchard::vbios::saved::report({aperture,sizeof(aperture)},true,true) : 77;
    std::fill_n(static_cast<volatile uint8_t *>(aperture),sizeof(aperture),uint8_t(0));
    return rc;
}
