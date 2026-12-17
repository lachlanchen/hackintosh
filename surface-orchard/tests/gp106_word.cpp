// SPDX-License-Identifier: MIT
#include "../gpu/gp106/Qualification.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace orchard;
constexpr uint64_t now=30000000000;

struct Port {
    uint16_t command, status=0x10;
    unsigned reads=0, writes=0, suppress=0, late=0;
    uint16_t configRead16(uint8_t at) {
        ++reads;
        assert(at==4 || at==6);
        return at==4 ? command : status;
    }
    void configWrite16(uint8_t at,uint16_t value) {
        assert(at==4 && (value^command)==2 && writes<2);
        if (++writes!=suppress) command=value;
        if (writes==late) status|=0x2000;
    }
};

static void ranges() {
    const auto yes=[] { return true; };
    for (const bool open:{false,true}) {
        for (uint32_t word=0;word<=UINT16_MAX;++word) {
            const auto idle=uint16_t(word);
            Port wrong{uint16_t(idle|(open?0:2))};
            const bool legal=word==0 || word==0x400;
            auto change=decodeWord(wrong,idle,open,yes);
            assert(change==(legal ? WordChange::confirmed : WordChange::denied));
            assert(wrong.writes==unsigned(legal));
            for (uint16_t input:{uint16_t(0),uint16_t(0x400)}) {
                const auto before=uint16_t(input|(open?0:2));
                Port c{idle};
                change=decodeWord(c,input,open,yes);
                assert(change==(before==word ? WordChange::confirmed : WordChange::denied));
                assert(c.writes==unsigned(before==word) && c.command==(word^(c.writes*2)));
                Port s{before,idle};
                const bool clean=(word&0xf918)==0x10;
                const bool allowed=clean || (!open && word!=0xffff && (word&16));
                change=decodeWord(s,input,open,yes);
                assert(change==(!allowed ? WordChange::denied :
                                clean ? WordChange::confirmed : WordChange::uncertain));
                assert(s.writes==unsigned(allowed) && s.status==idle);
                assert(s.command==(before^(s.writes*2)));
            }
        }
    }
    std::puts("Word decode: 655360 idle, command and Status cases; no Status stores.");
}

struct Card {
    PowerDrain &power;
    Port pci;
    unsigned interruption=0, checks=0, bars=0;
    bool opened=false, expired=false, lost=false;
    Config sample() const { return {true,pci.command,0}; }
    bool openExclusive() { assert(!opened); return opened=true; }
    bool mapBAR0Page() const { return opened; }
    WordChange changeDecode(Config initial,bool enable,const PowerDrain &window) {
        assert(opened && &window==&power);
        return decodeWord(pci,initial.command,enable,[&] {
            if (++checks==interruption) {
                assert(power.will(now)==PowerDrain::waitUs);
                if (lost) power.retire();
            }
            return enable ? power.running() : power.restoring([&] {
                return now+(expired ? PowerDrain::sendNs : 10);
            });
        });
    }
    uint32_t readBoot0() {
        assert(opened && pci.writes==1 && (pci.command&2) && power.running() &&
               (pci.status&0xf918)==0x10 && !bars++);
        return 0x136000a1;
    }
};

static void identifyOnce() {
    for (uint16_t idle:{uint16_t(0),uint16_t(0x400)}) {
        for (unsigned fault=0;fault<=4;++fault) {
            PowerDrain power;
            assert(power.enter());
            Card card{power,{idle}};
            if (fault<=2) card.pci.suppress=fault;
            else card.pci.late=fault-2;
            Evidence e{};
            const char *state=identify(card,e,power,true);
            assert((!std::strcmp(state,"GP106-identified"))==!fault);
            assert(Qualification::confirmed(e,card.sample())==!fault);
            assert(card.bars==unsigned(fault!=1 && fault!=3));
            assert(card.pci.command==(idle|(fault==2 ? 2 : 0)));
            assert(card.pci.writes==(fault==1 ? 1u : 2u));
        }
        for (unsigned kind=0;kind<3;++kind) for (unsigned point=1;point<=12;++point) {
            PowerDrain power;
            assert(power.enter());
            Card card{power,{idle},point};
            card.expired=kind==1;
            card.lost=kind==2;
            Evidence e{};
            const auto result=identify(card,e,power,true);
            assert(!power.running() && std::strcmp(result,"GP106-identified"));
            assert(card.bars==unsigned(point>6) && card.checks>=point);
            const bool canUndo=!kind || point>9;
            assert(card.pci.writes==(point<=3 ? 0u : canUndo ? 2u : 1u));
            assert(card.pci.command==(idle|(point>3 && !canUndo ? 2 : 0)));
        }
    }
    PowerDrain d;
    assert(!d.restoring([] { return now; }) && d.enter() && d.will(now));
    assert(!d.restoring([] { return now-1; }));
    assert(d.restoring([] { return now+PowerDrain::sendNs-1; }));
    assert(!d.restoring([&] { d.retire(); return now; }));
    std::puts("Word decode: identification, four lost writes, four late errors and 72 interrupted probes.");
}

int main() {
    ranges();
    identifyOnce();
}
