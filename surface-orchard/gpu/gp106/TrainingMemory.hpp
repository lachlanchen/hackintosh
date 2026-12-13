#pragma once
#include <IOKit/IOTypes.h>
#include "TrainingLayout.hpp"

class IOMapper;
class IODMACommand;
class IOBufferMemoryDescriptor;

namespace orchard::pascal {
namespace channel { class QueueBacking; class QueueControl; }
// Owns unpublished backing. A channel owner must quiesce/unbind before teardown.
// Sleepable, single-owner operations, never called from interrupt context.
class TrainingMemory {
public:
    TrainingMemory() = default;
    ~TrainingMemory();
    TrainingMemory(const TrainingMemory &) = delete;
    TrainingMemory &operator=(const TrainingMemory &) = delete;

    IOReturn prepare(IOMapper &deviceMapper, uint32_t runBase, IOReturn &cleanup);
    IOReturn checkInitialImage();
    // Only for unpublished backing or a channel already stopped and unbound.
    IOReturn discard();
    uint64_t rootIOVA() const { return reference_ || failed_ ? 0 : root_; }
    struct Sample { uint32_t token, weightBits[32]; };
    // Exactly one outstanding launch. A corrupt result requires teardown, not a retry.
    IOReturn readStep(unsigned index, Sample &out);
private:
    friend class channel::QueueBacking;
    friend class channel::QueueControl;
    IOReturn checkMapping();
    void clearReference();
    IOReturn fault(IOReturn reason) { failed_=true; return reason; }
    uint8_t *reference_ = nullptr;
    IOBufferMemoryDescriptor *memory_ = nullptr;
    IODMACommand *command_ = nullptr;
    bool prepared_ = false;
    bool failed_ = false;
    bool claimed_ = false;
    unsigned next_ = 0;
    uint64_t root_ = 0;
    vm::DmaPages pages_{};
    uint32_t runBase_ = 0;
};
}
