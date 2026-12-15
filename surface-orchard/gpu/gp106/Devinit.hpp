// SPDX-License-Identifier: MIT
#pragma once
#include "Vbios.hpp"

namespace orchard::vbios::devinit {
// PMU capacity comes from its own HWCFG, not PCI BAR length or VRAM size.
struct Footprint {
    uint32_t instructionEnd, dataEnd, tags, zeroWords;
};
struct Plan {
    Footprint init, preos;
};
enum class Result : uint8_t {
    invalidImage, badCapacity, missingPreos, badPlacement, fits,
    stale, interrupted, timedOut, badReceipt, traceComplete
};

Result size(firmware::Bytes rom, uint32_t hwcfg, bool requirePreos, Plan &out);

// Offline transcript. No MMIO address, device pointer, firmware selection
// or endpoint capable of starting a controller lives here.
enum class Step : uint8_t {
    reset, instructionMode, tag, instruction, dataMode, data, vector, poll, clearHalt
};
struct Operation { Step step; uint32_t value; };
struct Sample {
    uint64_t generation, us;
    uint32_t hwcfg, control, scratch;
};
struct Recorder {
    virtual bool record(Operation op, Sample &after) = 0;
protected:
    ~Recorder() = default;
};

// The caller owns an immutable ROM for the entire synchronous replay.
// Only synthetic inputs go to a recorder in the offline checker.
Result replay(firmware::Bytes rom, bool requirePreos, Sample initial, Recorder &trace);
}
