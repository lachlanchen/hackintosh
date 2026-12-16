// SPDX-License-Identifier: MIT
#pragma once
#include "Devinit.hpp"
#include "PmuCapacity.hpp"

#if !defined(ORCHARD_PMU_SEQUENCE) || defined(ORCHARD_PMU_WINDOW) || defined(ORCHARD_BOARD_WINDOW)
#error "Separate PPWR object only; the board reader is read-only"
#endif

namespace orchard::pascal::pmu {
// Private PPWR operations, port zero. No raw address, board access,
// firmware selection or mechanism for an application to submit data.
enum class Input : uint32_t {
    engine=page+0x3c0, idle=page+0x04c, dma=page+0x10c, size=page+0x108,
    control=page+0x100, irq=page+0x008, scratch=0x2240c
};
enum class Output : uint32_t {
    engine=page+0x3c0, dma=page+0x10c, vector=page+0x104, start=page+0x100,
    instructionMode=page+0x180, instruction=page+0x184, tag=page+0x188,
    dataMode=page+0x1c0, data=page+0x1c4, clear=page+0x004
};
enum class Service : uint8_t { mask, subsystemClock, blockClock, unmask };

// A board owner must hold an exclusive power and interrupt lease and
// the original immutable ROM for the whole request. now() returns zero
// on loss of that authority. Recheck at each operation, not only here.
class Transport {
public:
    virtual uint64_t now(uint64_t generation)=0;
    virtual bool read(Input,uint32_t &)=0;
    virtual bool write(Output,uint32_t)=0;
    virtual bool service(Service)=0;
    virtual bool delay(unsigned us)=0;
protected:
    ~Transport()=default;
};

struct Request {
    uint64_t generation,issuedUs;
    uint32_t hwcfg;
    bool preos;
};
enum class Progress : uint8_t { refused, isolated, completed };
struct Receipt {
    Progress state;
    vbios::devinit::Result transfer;
};

class Sequence final {
    bool consumed_=false;
public:
    Sequence()=default;
    Sequence(const Sequence &)=delete;
    Sequence &operator=(const Sequence &)=delete;
    [[nodiscard]] Receipt run(Transport &,firmware::Bytes,const Request &);
};
}
