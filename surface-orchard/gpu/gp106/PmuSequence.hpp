// SPDX-License-Identifier: MIT
#pragma once
#include "Devinit.hpp"
#include "PmuCapacity.hpp"

#if !defined(ORCHARD_PMU_SEQUENCE) || defined(ORCHARD_PMU_WINDOW) || defined(ORCHARD_BOARD_WINDOW)
#error "Separate PPWR object only; the board reader is read-only"
#endif
#if defined(ORCHARD_NESTED_POLL) && (!defined(ORCHARD_NESTED_PORT) || !defined(ORCHARD_PMU_POLL))
#error "The nested poller requires its isolated nested port"
#endif
#if defined(ORCHARD_NESTED_DECODE) && (!defined(ORCHARD_NESTED_POLL) || !defined(ORCHARD_PMU_DECODE))
#error "Nested PCI decode requires the isolated nested poller"
#endif
#if defined(ORCHARD_NESTED_POST) && (!defined(ORCHARD_NESTED_DECODE) || !defined(ORCHARD_PMU_POST) || \
    (!defined(ORCHARD_NESTED_COPY) && (!defined(ORCHARD_CAPACITY_ONLY) || !defined(ORCHARD_INVENTORY_ONLY))) || \
    !defined(ORCHARD_ENGINE_PATHS) || \
    defined(ORCHARD_PMU_FENCED) || defined(ORCHARD_POWER_VISIT))
#error "Only the nested decoder can own the isolated post inventory"
#endif
#if defined(ORCHARD_NESTED_LOAD) && (!defined(ORCHARD_GP106_NESTED) || \
    (defined(ORCHARD_PMU_PORT) && !defined(ORCHARD_NESTED_POST)))
#error "The stopped load receipt is for the isolated nested post path only"
#endif
#if defined(ORCHARD_NESTED_ROUTES) && (!defined(ORCHARD_NESTED_PORT) || !defined(ORCHARD_NESTED_LOAD))
#error "The nested route survey requires the stopped load receipt"
#endif
#if defined(ORCHARD_NESTED_COPY)
// No PFIFO window during initialization. Only the later copy owner
// may survey FIFO under its own grant, after restoring PCI Command.
#if !defined(ORCHARD_GP106_NESTED) || !defined(ORCHARD_NESTED_PORT) || !defined(ORCHARD_NESTED_LOAD) || \
    !defined(ORCHARD_COLD_COPY) || !defined(ORCHARD_COLD_WATCH) || !defined(ORCHARD_COLD_OPEN) || \
    !defined(ORCHARD_COLD_SERVICE) || !defined(ORCHARD_COLD_JOB) || !defined(ORCHARD_COPY_CARD) || \
    !defined(ORCHARD_ROUTE_PROBE) || !defined(ORCHARD_PMU_PORT) || defined(ORCHARD_PMU_HOST) || \
    defined(ORCHARD_INVENTORY_ONLY) || defined(ORCHARD_PMU_ROUTES) || defined(ORCHARD_NESTED_ROUTES)
#error "The nested handoff requires a separate copy grant after stopped DEVINIT"
#endif
#elif defined(ORCHARD_NESTED_PORT)
#if !defined(ORCHARD_GP106_NESTED) || !defined(ORCHARD_PMU_PORT) || defined(ORCHARD_COLD_COPY) || \
    defined(ORCHARD_PMU_HOST) || (defined(ORCHARD_PMU_POLL) != defined(ORCHARD_NESTED_POLL)) || \
    (defined(ORCHARD_PMU_DECODE) != defined(ORCHARD_NESTED_DECODE)) || \
    (defined(ORCHARD_PMU_POST) != defined(ORCHARD_NESTED_POST)) || \
    (defined(ORCHARD_ROUTE_PROBE) != defined(ORCHARD_NESTED_ROUTES)) || \
    (defined(ORCHARD_PMU_ROUTES) != defined(ORCHARD_NESTED_ROUTES)) || \
    defined(ORCHARD_COPY_CARD)
#error "Separate nested port only; no generic writer, controller or copy path"
#endif
#elif defined(ORCHARD_GP106_NESTED) && (defined(ORCHARD_PMU_PORT) || defined(ORCHARD_COLD_COPY))
#error "Do not attach the nested sequencer to a generic MMIO transport"
#endif

namespace orchard::pascal::pmu {
// Private PPWR operations, port zero. No raw address, board access,
// firmware selection or mechanism for an application to submit data.
enum class Input : uint32_t {
    engine=page+0x3c0, idle=page+0x04c, dma=page+0x10c, size=page+0x108,
    control=page+0x100, irq=page+0x008, scratch=0x2240c,
    mask=page+0x018, destination=page+0x01c, externalStatus=page+0x16c
};
enum class Output : uint32_t {
    engine=page+0x3c0, dma=page+0x10c, vector=page+0x104, start=page+0x100,
    instructionMode=page+0x180, instruction=page+0x184, tag=page+0x188,
    dataMode=page+0x1c0, data=page+0x1c4, clear=page+0x004,
    clearMask=page+0x014, setMask=page+0x010, destination=page+0x01c,
    slcg0=page+0x134, slcg1=page+0xa74, slcg2=page+0xe74, blcg=page+0xa70
};
enum class Clock : uint8_t { unknown, leave, production };
enum class Route : uint32_t { disableStall=0x180, disableNonstall=0x184, enableStall=0x160 };
constexpr uint32_t pmuUnit=1u<<24;

namespace delivery {
// GP106 uses GK20A PMU routing with GP10B MC set/clear aliases.
constexpr uint32_t halt=16, enabled=0xf3, destination=0xff01ff52, externalValid=1u<<31;
// Only HALT belongs to the ROM worker. A concurrent watchdog, SWGEN0
// or external error takes precedence, including a latched error.
constexpr uint32_t unexpected=((enabled&destination)&~halt)|0x20;
static_assert(unexpected==0x62);
}

// The board owner serializes both MC restore words and the clock policy.
// "leave" is a known no-op, not permission to program a disable value.
struct Controls {
    uint64_t generation;
    uint32_t stall,nonstall;
    Clock subsystem,block;
};

// A board owner must hold an exclusive power and interrupt lease and
// the original immutable ROM for the whole request. now() returns zero
// on loss of that authority. Recheck at each operation, not only here.
class Transport {
public:
    virtual uint64_t now(uint64_t generation)=0;
    virtual bool read(Input,uint32_t &)=0;
    virtual bool write(Output,uint32_t)=0;
#ifdef ORCHARD_NESTED_LOAD
    // One word, one receipt. There is no retry on an uncertain store.
    virtual bool load(Output,uint32_t,uint32_t hwcfg,uint32_t marker)=0;
#endif
    // Snapshot only while the IRQ handler is installed and both leases
    // are live. Route changes the selected restore word and writes only
    // pmuUnit to the MC set/clear alias under the same exclusive lock.
    virtual bool controls(Controls &)=0;
    virtual bool route(Route,uint32_t before,uint32_t after)=0;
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
#ifdef ORCHARD_GP106_NESTED
    // Separate one-shot entry. Never retry a refused run() on the same owner.
    [[nodiscard]] Receipt runStopped(Transport &,firmware::Bytes,const Request &);
#endif
};
}
