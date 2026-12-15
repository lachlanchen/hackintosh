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

// A serialized owner must drain posted writes before every sample. The
// two pending words are for this runlist and the shared preemption unit.
struct ChannelReading {
    uint64_t generation, ticket, ordinal, nowUs;
    uint32_t channel, group, route, instance, schedule, preemption;
    bool exclusive, drained, faultFree, enginesIdle;
};

enum class Action {
    refused, bind, start, insert, wait, online, stop, preempt, remove, unbind, released
};
// Data only. A nonzero mask denotes a masked update; insert/remove are
// indivisible pairs (data then tail). No access to a register aperture.
struct ChannelCommand {
    Action action;
    uint32_t offset=0, mask=0, data=0, tail=0;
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
    // Only a prepared claim may advance. No further start operations
    // after online; the next call must begin retirement.
    ChannelCommand advance(const gr::Input &, ChannelReading, bool retiring);
    static constexpr uint64_t budgetUs=150000;
    static constexpr unsigned maxWaits=128;
private:
    enum class Phase { idle, prepared, binding, starting, inserting, live,
                       stopping, preempting, removing, unbinding, done, failed };
    ChannelCommand refuse();
    QueueBacking &queue_;
    const frame::Arena &arena_;
    const frame::Grant grant_;
    const uint64_t serial_;
    bool consumed_=false;
    Phase phase_=Phase::idle;
    RunlistCommand commit_{};
    uint64_t ordinal_=0, lastUs_=0, beganUs_=0;
    unsigned waits_=0;
};
}
