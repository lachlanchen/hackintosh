// SPDX-License-Identifier: MIT
#pragma once
#include "GrWorkspace.hpp"
#include "TrainingMemory.hpp"

namespace orchard::pascal::channel {
// Single owner, sleepable worker. No VRAM transfer, binding or queue writes
// to hardware. Never destroy or discard an owner while a channel can run.
class QueueBacking {
public:
    QueueBacking() = default;
    ~QueueBacking();
    QueueBacking(const QueueBacking &) = delete;
    QueueBacking &operator=(const QueueBacking &) = delete;

    // Input mappings must be empty. On success they describe the private
    // allocations. All caller-owned output is scratch until this succeeds.
    IOReturn prepare(IOMapper &, gr::Input &, Image &, gr::Overlay &,
                     uint8_t *workspace, size_t capacity, IOReturn &cleanup);
    TrainingMemory *backing();
    // After checkInitialImage(), before binding and before each submission.
    IOReturn checkQueue(uint64_t root);
    IOReturn discard();
private:
    IOReturn allocate(IOMapper &, Mappings &);
    IOReturn verifyRing();
    TrainingMemory training_;
    IOBufferMemoryDescriptor *ring_ = nullptr;
    IODMACommand *command_ = nullptr;
    uint8_t *reference_ = nullptr;
    uint64_t root_ = 0;
    bool prepared_ = false, poisoned_ = false;
};
}
