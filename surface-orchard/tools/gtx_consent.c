// SPDX-License-Identifier: GPL-2.0-only
// Desktop confirmation only. This program has no command path to the GPU.
#include "DeviceConsent.h"
#include <string.h>

int main(int argc, const char **argv)
{
    if (!getuid() || getuid()!=geteuid() || argc!=2) return 77;
    if (!strcmp(argv[1], "--check-console")) return orchardLocalUser() ? 0 : 77;
    if (strcmp(argv[1], "--confirm-status") || tcgetpgrp(STDERR_FILENO)!=getpgrp()) return 77;
    return orchardLocalConfirm(STDOUT_FILENO, CFSTR("Orchard: check GTX 1060 status once?"),
        CFSTR("This may freeze the Mac or blank its screen. Continue only at the Surface with work saved, "
              "screen visible, cameras closed, lights off, base, charger and separate network connected. "
              "No ROM read, firmware execution or automatic retry."), CFSTR("Check Once")) ? 0 : 77;
}
