// SPDX-License-Identifier: MIT
#pragma once
#include "RadioTrial.hpp"

class IOPCIDevice;
class IOService;
namespace orchard::radio {
// Unlinked experiment. A serialized client owns the provider open,
// power generation and close. No PCI power or command writes here.
Result qualify(IOPCIDevice &,IOService &,const uint64_t &generation);
}
