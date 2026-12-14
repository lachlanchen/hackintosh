// SPDX-License-Identifier: GPL-2.0-only
    uint8_t activeMac[6]{};
    enum class Step : uint32_t {
        none, latency, address, readback, identity, decode, stale, lookup,
        duplicate, channel, filter, policy, missing, submit, pending, associated, rejected,
        extended, linkUpdate, qos
    };
    struct JoinTotals {
        uint32_t version=1, latency=0, addresses=0, writes=0, verified=0, faults=0;
        uint32_t candidates=0, submitted=0, connected=0, step=0, result=0;
    } joins{};
    IOReturn record(Step,IOReturn);
    IOReturn changeAddress(const uint8_t *);
    bool addressReady();
    bool publishing=false, fastLaneAdvertised=false;
    IOReturn updateLink(const void *);
