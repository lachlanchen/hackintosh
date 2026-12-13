#include "../gpu/gp106/Qualification.hpp"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <thread>
using namespace orchard;

static void failure(Evidence e, Config closed, bool published=true) {
    Qualification gate;
    Config expected{};
    assert(!gate.beginMemory(expected));
    assert(gate.beginIdentity());
    assert(!gate.beginIdentity() && !gate.beginMemory(expected));
    assert(!gate.finishIdentity(e,closed,published));
    assert(!gate.beginIdentity() && !gate.beginMemory(expected));
}

static void race(Evidence e) {
    Qualification gate;
    std::atomic<unsigned> won{0};
    std::thread contenders[8];
    auto parallel=[&](auto attempt) {
        won=0;
        for (auto &t:contenders) t=std::thread(attempt);
        for (auto &t:contenders) t.join();
        assert(won==1);
    };
    parallel([&] { if (gate.beginIdentity()) ++won; });
    assert(gate.finishIdentity(e,e.initial,true));
    assert(!gate.finishIdentity(e,e.initial,true));
    parallel([&] {
        Config expected{};
        if (gate.beginMemory(expected)) {
            assert(same(expected,e.initial));
            ++won;
        }
    });
    Config expected{};
    assert(!gate.beginIdentity() && !gate.beginMemory(expected));
}

int main() {
    unsigned cases=0,accepted=0;
    for (uintptr_t original=0;original<16;++original)
        for (uintptr_t current=0;current<16;++current)
            for (uintptr_t selected=0;selected<16;++selected)
                for (uintptr_t parent=0;parent<16;++parent) {
                    MapperBinding binding{original};
                    const bool allowed=(original==4 || original==8 || original==12) && original==current;
                    const bool device=(selected==4 || selected==8 || selected==12) &&
                                       selected!=original && selected==parent;
                    assert(binding.ready(current)==allowed);
                    assert(binding.bound(current,selected,parent)==(allowed && device));
                    accepted+=allowed && device;
                    ++cases;
                }
    assert(cases==65536 && accepted==6);
    puts("PASS: 65536 mapper transitions including sentinels and changed device ownership.");
    Evidence one{{true,0,0},0x136000a1,true,true,true};
    for (unsigned cmd=0;cmd<=0xffff;++cmd) {
        one.initial.command=cmd;
        if (cmd==0 || cmd==0x400) race(one);
        else failure(one,one.initial);
    }
    one.initial.command=0;
    for (unsigned bit=0;bit<32;++bit) {
        Evidence e=one;
        e.boot0^=1u<<bit;
        failure(e,e.initial);
    }
    failure(one,one.initial,false);
    for (auto bad: {Config{false,0,0},Config{true,0x400,0},Config{true,4,0},Config{true,0,3}})
        failure(one,bad);
    for (auto flag:{&Evidence::read,&Evidence::changed,&Evidence::restored}) {
        Evidence e=one;
        e.*flag=false;
        failure(e,e.initial);
    }
    puts("PASS: 65536 PCI command states, 32 changed BOOT0 bits, incomplete cleanup and one-shot races.");
}
