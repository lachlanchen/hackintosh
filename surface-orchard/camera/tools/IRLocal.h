// SPDX-License-Identifier: GPL-2.0-only
#pragma once
// Keep the local symbol name in the two reviewed IR executables.
#define orchardLocalUser irConsole
#include "../../tools/DeviceConsent.h"
#undef orchardLocalUser

// The white indicator and a separate click in the viewer are still required.
static bool irConfirm(CFStringRef title, CFStringRef text, CFStringRef button)
{
    return orchardLocalConfirm(STDOUT_FILENO, title, text, button);
}
