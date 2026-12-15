// SPDX-License-Identifier: MIT
#pragma once
#include "FrameArena.hpp"
#include "QueueBacking.hpp"

namespace orchard::pascal::channel {
// Evidence from a serialized owner, not a PCI address or an application
// argument. The runlist ID routes the engine. runQueue selects a queue
// within that runlist. Never infer one from the other.
struct RunlistReading {
    uint64_t generation, ticket, ordinal, offset;
    uint32_t id, queues;
    bool idle, exclusive;
};
struct RunlistCommand {
    uint32_t vramPage, idCount;
};

// Verify a frozen one-group/one-channel image. This produces two data
// words, not an MMIO interface. The owner must keep all inputs pinned.
class Runlist final {
public:
    Runlist(QueueBacking &,const frame::Arena &,frame::Grant);
    Runlist(const Runlist &)=delete;
    Runlist &operator=(const Runlist &)=delete;
    bool encode(const gr::Input &,const Image &,const gr::Overlay &,const uint8_t *workspace,
                size_t bytes,RunlistReading first,RunlistReading second,
                const uint8_t *snapshot,size_t length,RunlistCommand &);
private:
    QueueBacking &queue_;
    const frame::Arena &arena_;
    const frame::Grant grant_;
    const uint64_t serial_;
    bool consumed_=false;
};
}
