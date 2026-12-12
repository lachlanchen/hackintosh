#include "RearCalibration.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <string>

using namespace orchard::rear;

struct Sensor {
    std::array<uint8_t,0x6000> regs{};
    std::string events;
    unsigned operations=0, failAt=0, checks=0, darkAt=0, corrupt=0, badID=0, ids=0, streams=0;
    char pinFault=0;
    bool busy=false, led=false, clock=false, reset=false;
    bool idle(Pin) { return !busy; }
    bool set(Pin pin,bool high) {
        char c=(high?"LCR":"lcr")[static_cast<int>(pin)];
        events+=c;
        if (c==pinFault) return false;
        if (pin==Pin::led) { assert(high || (!reset && !clock)); led=high; }
        if (pin==Pin::clock) { assert(!high || led); clock=high; }
        if (pin==Pin::reset) { assert(!high || (led && clock)); reset=high; }
        return true;
    }
    void wait(unsigned ms) { assert(ms==1 || ms==2 || ms==5 || ms==12); }
    bool lit() { return led && ++checks!=darkAt; }
    bool readID(uint8_t (&out)[3]) {
        assert(led && reset && clock);
        out[0]=0; out[1]=0x88; out[2]=++ids==badID ? 0 : 0x65;
        return ++operations!=failAt;
    }
    bool writeByte(uint16_t addr,uint8_t value) {
        assert(led && reset && clock && ids>0);
        if (addr==0x0103) { assert(value==1); regs.fill(0); regs[0x5002]=0x81; }
        if (addr==0x0100 && value) {
            assert(ids==2 && regs[0x5e00]==0x80 && regs[0x5002]==0x85 && value==1);
            assert(++streams==1);
        }
        regs.at(addr)=value; // Simulate a lost acknowledgement after the write.
        return ++operations!=failAt;
    }
    bool readByte(uint16_t addr,uint8_t &value) {
        assert(led && reset && clock);
        value=regs.at(addr) ^ (addr==corrupt);
        return ++operations!=failAt;
    }
};

struct Receiver {
    char fault=0;
    unsigned starts=0, stops=0, validates=0;
    bool start() { assert(!starts++); return fault!='b'; }
    bool collect(Sensor &dev) {
        assert(starts==1 && !stops && dev.regs[0x0100]==1 && dev.led && dev.regs[0x5e00]==0x80);
        if (fault=='p') dev.regs[0x5e00]=0;
        return fault!='c';
    }
    bool stop() { assert(!stops++); return fault!='s'; }
    bool valid() { assert(stops && !validates++); return fault!='v'; }
};

int main() {
    Sensor dev;
    Receiver rx;
    assert(checkBars(dev,rx)==Bars::passed);
    assert(dev.events=="LCRrcl" && !dev.led && !dev.regs[0x0100] && rx.validates==1);
    const auto total=dev.operations, lights=dev.checks;
    assert(total>290 && lights>548);
    for (unsigned i=1;i<=total;++i) {
        dev={}; rx={}; dev.failAt=i;
        assert(checkBars(dev,rx)!=Bars::passed && rx.stops==1 && !rx.validates);
        assert(!dev.led && !dev.reset && !dev.clock && !dev.regs[0x0100]);
    }
    for (unsigned i=1;i<=lights;++i) {
        dev={}; rx={}; dev.darkAt=i;
        assert(checkBars(dev,rx)!=Bars::passed && rx.stops==1 && !dev.led && !rx.validates);
    }
    for (unsigned i:{1u,2u}) {
        dev={}; rx={}; dev.badID=i;
        assert(checkBars(dev,rx)==Bars::identity && !rx.starts && !dev.streams && !dev.led);
        if (i==1) assert(dev.operations==1);
    }
    for (unsigned reg:{0x0100,0x3018,0x3031,0x4850,0x4851,0x3808,0x3809,0x380a,0x380b,
                       0x380c,0x380d,0x380e,0x380f,0x5e00}) {
        dev={}; rx={}; dev.corrupt=reg;
        assert(checkBars(dev,rx)!=Bars::passed && !rx.starts && !dev.streams);
    }
    for (char c:std::string("bcpsv")) {
        dev={}; rx={}; rx.fault=c;
        auto result=checkBars(dev,rx);
        assert(result!=Bars::passed && !dev.led && !dev.regs[0x0100]);
        if (c=='s') assert(result==Bars::shutdown && !rx.validates);
        if (c=='v') assert(result==Bars::invalid && rx.validates);
    }
    for (char c:std::string("LCRrcl")) {
        dev={}; rx={}; dev.pinFault=c;
        auto result=checkBars(dev,rx);
        assert(result!=Bars::passed);
        if (c>='a') assert(result==Bars::shutdown && dev.led && !rx.validates);
        else assert(!dev.streams && !rx.starts);
    }
    dev={}; rx={}; dev.busy=true;
    assert(checkBars(dev,rx)==Bars::busy && dev.events.empty() && !rx.starts);
    printf("Rear calibration: %u bus steps, %u indicator checks, all failures injected (simulated).\n",
           total,lights);
}
