// SPDX-License-Identifier: MIT
#pragma once
#include "RadioTrial.hpp"

class IOPCIDevice;
class IOService;
namespace orchard::radio {
// Called only with a client-owned open. No PCI power or command writes.
Result qualify(IOPCIDevice &,IOService &,const uint64_t &generation);

// The isolated test owns one open from a previously idle controller.
// It has no firmware, BAR, power management or bus-master operations.
Result qualifyClosed(IOPCIDevice &,IOService &,const uint64_t &generation);
}
