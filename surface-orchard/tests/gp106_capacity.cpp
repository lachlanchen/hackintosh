// SPDX-License-Identifier: MIT
#include "../gpu/gp106/CapacityTrial.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace orchard;
using namespace orchard::pascal::frame;

#ifdef ORCHARD_DOMAIN_LEASE
class IOMapper {
public:
    uint64_t registration;
    unsigned references=1;
    uint64_t getRegistryEntryID() const { return registration; }
    void retain() { ++references; }
    void release() { assert(references>1); --references; }
};
#endif

struct Surface {
    Receipt fixed{{true,0,0},71,72,73};
    unsigned fault=0, lose=0, checks=0, stale=0, pins=0, reads=0, writes=0;
    bool opened=false, closed=false, decoded=false, removed=false;
    Config pciState(uint64_t id) {
        assert(id==fixed.endpoint);
        if (++checks==lose) removed=true;
        if (removed) return {false,0xffff,-1};
        return {true,static_cast<uint16_t>(fixed.initial.command|(decoded?2:0)),0};
    }
    bool open() { assert(!opened && !closed); opened=fault!=1; return opened; }
    bool pin(Receipt r,uint32_t &base) {
        assert(opened && !decoded && !reads && r.mapper==fixed.mapper);
        base=fault==2 ? 0 : fault==3 ? 1 : 0xe0000000;
        return fault!=4;
    }
    bool bound(Receipt r) {
        assert(opened && r.generation==fixed.generation);
        return ++pins!=stale;
    }
    bool memoryEnable(bool value) {
        assert(opened && !removed && decoded!=value);
        ++writes;
        const bool was=decoded;
        if (fault==5) return true;
        if (fault!=6 && !(fault==7 && !value)) decoded=value;
        return was;
    }
#ifdef ORCHARD_WORD_REVIEW
    uint16_t configRead16(uint8_t offset) const {
        assert((offset==4 || offset==6) && opened && !removed);
        return offset==6 ? 0x10 : uint16_t(fixed.initial.command|(decoded?2:0));
    }
    void configWrite16(uint8_t offset,uint16_t value) {
        assert(offset==4 && value==(fixed.initial.command|(decoded?0:2)));
        memoryEnable(!decoded);
    }
    WordChange changeDecode(Receipt receipt,bool enable) {
        return decodeWord(*this,receipt.initial.command,enable,[&] { return opened && !removed; });
    }
#endif
    bool read(Lease lease,Reading &r) {
        assert(lease.valid() && lease.generation==fixed.generation && !lease.previous &&
               lease.base==0xe0000000 && lease.command==(fixed.initial.command|2));
        assert(opened && decoded && !removed && reads++==0);
        r={{73,1,0x136000a1,0x307},{73,2,0x136000a1,0x307}};
        switch (fault) {
        case 8: return false;
        case 9: ++r.second.sizeWord; break;
        case 10: ++r.second.boot0; break;
        case 11: ++r.first.generation; ++r.second.generation; break;
        case 12: ++r.first.ordinal; ++r.second.ordinal; break;
        case 13: r.first.sizeWord=r.second.sizeWord=~0u; break;
        case 14: decoded=false; break;
        case 16: r.first.sizeWord=r.second.sizeWord=0x40000307; break;
        }
        return true;
    }
#ifdef ORCHARD_INVENTORY_ONLY
#ifdef ORCHARD_BOARD_WINDOW
#ifdef ORCHARD_PMU_WINDOW
    BoardEvidence evidence{BoardStatus::Layout,0x86061234,2,true,0x40009,0x140009,
                           {pascal::pmu::State::sufficient,20,9}};
#elif defined(ORCHARD_BOOT_LIMITS)
    BoardEvidence evidence{BoardStatus::Layout,0x86061234,2,true,0x40009,0x140009};
#else
    BoardEvidence evidence{BoardStatus::Layout,0x86061234,2,true};
#endif
    bool readBoard(Lease lease,BoardEvidence &r) {
        Reading tmp{};
        if (!read(lease,tmp)) return false;
        r=evidence;
        return true;
    }
    void checkBoard(bool success=false) {
        BoardEvidence r{BoardStatus::None,13,14,true};
#ifdef ORCHARD_BOARD_AUDIT
        BoardAudit audit;
        const auto error=readCapacity(*this,fixed,r,&audit);
        assert(audit.closed==closed && audit.restored==(closed && !decoded && !removed));
        assert(audit.released==(audit.restored && fault!=15));
        assert(!std::strcmp(audit.cleanup(), !closed ? "not-observed" :
                            decoded || removed ? "pci-unconfirmed" :
                            fault==15 ? "owner-unconfirmed" : "postconditions-observed"));
        if (fault==8) assert(error && audit.released);
#else
        const auto error=readCapacity(*this,fixed,r);
#endif
        assert((!error)==success && !opened && reads<=1 && writes<=2);
        if (success) {
            assert(closed && !decoded && reads==1 && writes==2);
#ifdef ORCHARD_BOOT_LIMITS
            assert(r.initBlocks==evidence.initBlocks && r.combinedBlocks==evidence.combinedBlocks);
#ifdef ORCHARD_PMU_WINDOW
            assert(r.power.state==evidence.power.state && r.power.imem==evidence.power.imem &&
                   r.power.dmem==evidence.power.dmem);
#endif
#endif
            assert(r.state==evidence.state && r.version==evidence.version &&
                   r.images==evidence.images && r.preos==evidence.preos);
        } else {
            assert(r.state==BoardStatus::None && r.version==13 && r.images==14 && r.preos);
            if (!removed && fault!=7) assert(!decoded);
        }
    }
#endif
    bool read(Lease lease,Survey &r) {
        if (!read(lease,r.size)) return false;
        r.state=Observation::Complete;
        r.present=r.unshared=4;
#ifdef ORCHARD_ENGINE_PATHS
        r.paths=0xa1ffa444;
#endif
        switch (fault) {
        case 17: r.state=Observation::None; break;
        case 18: r.present=0; break;
        case 19: r.present=0x14; break;
        case 20: r.unshared=2; break;
        case 21: r.state=Observation::NeedsInit; break;
        case 22: r={Observation::UnknownTable,0,1,{}}; break;
        case 23: r={Observation::NeedsInit,0,0,{}}; ++r.size.first.sizeWord; break;
        case 24: r={Observation::UnknownTable,0,0,{}}; ++r.size.second.ordinal; break;
        case 25: r={Observation::NeedsInit,0,0,{}}; break;
        case 26: r={Observation::UnknownTable,0,0,{}}; break;
        }
#ifdef ORCHARD_ENGINE_PATHS
        if (fault==24 || fault==26) r.paths=0xa1000000;
#endif
        return true;
    }
#endif
    void close() { assert(opened && !closed); opened=false; closed=true; }
    bool released(Receipt r) {
        assert(!opened && closed && !decoded && !removed && r.endpoint==fixed.endpoint);
        return fault!=15;
    }
    void check(bool success=false) {
        Capacity out{7,8,{9,10}};
#ifdef ORCHARD_INVENTORY_ONLY
        Measurement result{Observation::None,97,93,out};
        auto status=readCapacity(*this,fixed,result);
#ifdef ORCHARD_BOARD_WINDOW
        assert(boardEligible(result)==(success && fault==25));
#endif
        if (success && fault>=25) {
            assert(!status && !opened && !decoded && reads==1 && writes==2 && closed);
            assert(result.state==(fault==25 ? Observation::NeedsInit : Observation::UnknownTable));
            assert(!result.present && !result.unshared && !result.size.nominal && !result.size.addressable);
            return;
        }
        if (success) assert(result.state==Observation::Complete && result.present==4 && result.unshared==4);
        else assert(result.state==Observation::None && result.present==97 && result.unshared==93);
        out=result.size;
#else
        auto status=readCapacity(*this,fixed,out);
#endif
        assert((status==nullptr)==success && !opened && reads<=1 && writes<=2);
        if (success) {
            assert(closed && reads==1 && writes==2 && !decoded);
            assert(out.nominal==6ULL<<30 && out.addressable==
                (fault==16 ? out.nominal/16*15 : out.nominal));
        } else {
            assert(out.nominal==7 && out.addressable==8 && out.interior.offset==9 &&
                   out.interior.bytes==10);
            if (!removed && fault!=7) assert(!decoded);
        }
    }
};

int main() {
    unsigned rejected=0;
    for (unsigned mask=0;mask<=0x400;mask+=0x400) {
        Surface good;
        good.fixed.initial.command=mask;
#ifdef ORCHARD_DOMAIN_LEASE
        IOMapper current{mask ? 72u : 0u}, replacement{current.registration};
        DomainLease<IOMapper> domain;
        good.fixed.mapper=current.registration;
        assert(!good.fixed.valid());
        good.fixed.domain=&domain;
        assert(!good.fixed.valid() && domain.acquire(current) && good.fixed.valid());
        assert(domain.same(current) && !domain.same(replacement));
#endif
        good.check(true);
#ifdef ORCHARD_BOARD_WINDOW
        Surface board;
        board.fixed=good.fixed;
        board.checkBoard(true);
        for (unsigned i=1;i<=board.checks+board.pins;++i) {
            Surface s;
            s.fixed=good.fixed;
            if (i<=board.checks) s.lose=i;
            else s.stale=i-board.checks;
            s.checkBoard();
            ++rejected;
        }
        for (unsigned i=1;i<=15;++i) {
            if (i>=9 && i<=13) continue;
            Surface s;
            s.fixed=good.fixed;
            s.fault=i;
            s.checkBoard();
            ++rejected;
        }
        const BoardEvidence variants[]={
            {BoardStatus::Shadowed,0,0,false}, {BoardStatus::NoHeader,0,0,false},
            {BoardStatus::Unrecognized,0,0,false},
#ifdef ORCHARD_BOOT_LIMITS
#ifdef ORCHARD_PMU_WINDOW
            {BoardStatus::Layout,1,8,false,0x40009,0,{pascal::pmu::State::reset,0,0}},
            {BoardStatus::Layout,1,8,false,0x40009,0,{pascal::pmu::State::occupied,4,9}},
            {BoardStatus::Layout,1,8,false,0x40009,0,{pascal::pmu::State::tooSmall,4,9}},
            {BoardStatus::Layout,1,8,true,0x40009,0x140009,{pascal::pmu::State::sufficient,4,9}},
            {BoardStatus::NoHeader,0,0,false,0,0,{pascal::pmu::State::reset,0,0}},
#endif
            {BoardStatus::Layout,1,8,false,0x40009},
            {BoardStatus::Layout,1,8,true,0x40009}, {BoardStatus::Layout,1,8,false,0x40009,0x140009},
            {BoardStatus::Layout,1,8,true,0x40009,0x30009}, {BoardStatus::Layout,1,8,true,0x40009,0x40008},
            {BoardStatus::Layout,1,8,true,0,0x40009}, {BoardStatus::NoHeader,0,0,false,0x20001},
#else
            {BoardStatus::Layout,1,8,false},
#endif
            {}, {BoardStatus::Initialized,0,0,false}, {BoardStatus::Layout,0,2,true},
            {BoardStatus::Layout,UINT32_MAX,2,false}, {BoardStatus::Layout,10,9,true},
            {BoardStatus::Layout,10,0,true}, {BoardStatus::Shadowed,1,0,false},
            {BoardStatus::NoHeader,0,1,false}, {BoardStatus::Unrecognized,0,0,true}
        };
        unsigned variant=0;
        for (auto r:variants) {
            Surface s;
            s.fixed=good.fixed;
            s.evidence=r;
            s.checkBoard(variant<4);
            rejected+=variant++>=4;
        }
#endif
#ifdef ORCHARD_INVENTORY_ONLY
        for (unsigned i=17;i<=26;++i) {
            Surface s;
            s.fixed=good.fixed;
            s.fault=i;
            s.check(i>=25);
            rejected+=i<25;
        }
#endif
        for (unsigned i=1;i<=16;++i) {
            Surface s;
            s.fixed=good.fixed;
            s.fault=i;
            s.check(i==16);
            rejected+=i!=16;
            if (i==5 || i==6) assert(s.writes==1 && !s.reads);
        }
        for (unsigned i=1;i<=good.checks;++i) {
            Surface s;
            s.fixed=good.fixed;
            s.lose=i;
            s.check();
            ++rejected;
        }
        for (unsigned i=1;i<=good.pins;++i) {
            Surface s;
            s.fixed=good.fixed;
            s.stale=i;
            s.check();
            assert(!s.decoded);
            ++rejected;
        }
        for (unsigned i=0;i<=8;++i) {
            CapacityGate g;
            Receipt r=good.fixed,t{};
            switch (i) {
            case 1: r.initial.card=false; break;
            case 2: r.initial.power=3; break;
            case 3: r.initial.command|=4; break;
#ifdef ORCHARD_DOMAIN_LEASE
            case 4: r.mapper^=72; break;
#else
            case 4: r.mapper=0; break;
#endif
            case 5: r.endpoint=0; break;
            case 6: r.mapper=r.endpoint; break;
            case 7: r.generation=0; break;
            }
            assert(!g.take(t) && g.arm(r,i!=8)==!i && !g.arm(good.fixed,true));
            assert(g.take(t)==!i && !g.take(t));
            if (!i) assert(same(t.initial,r.initial) && t.endpoint==r.endpoint &&
                           t.mapper==r.mapper && t.generation==r.generation);
            else ++rejected;
        }
#ifdef ORCHARD_DOMAIN_LEASE
        CapacityGate pending;
        Receipt empty{};
        assert(pending.arm(good.fixed,true));
        domain.retire();
        assert(!pending.take(empty) && !empty.domain && !good.fixed.valid() && current.references==1);
        Surface stale;
        stale.fixed=good.fixed;
        stale.check();
        assert(!stale.checks && !stale.writes && !stale.closed);
#endif
    }
    std::printf("GP106 capacity session: %u refusals, both PCI states and both size limits, simulated only.\n",rejected);
}
