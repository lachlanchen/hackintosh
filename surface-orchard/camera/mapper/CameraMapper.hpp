// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>

class IOPCIDevice;
class IOService;
struct oc_dev;
struct oc_cio2;

namespace orchard::cio2 {
// Requires an already open, idle device with a dedicated mapper. No open,
// BAR access, sensor power, DMA activation or calls to the capture driver.
enum class Result { refused, memory, binding, allocation, layout, sync, release, passed };
Result checkMaps(IOPCIDevice &,IOService &,const uint64_t &generation);
#ifdef ORCHARD_MAPPED_VIDEO
bool bindCapture(oc_dev &,oc_cio2 &,IOService &,const uint64_t &);
bool releaseCapture(oc_dev &);
bool activeCapture(oc_dev &);
#endif
}
