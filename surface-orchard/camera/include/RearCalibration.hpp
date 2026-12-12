#pragma once
#include <stdint.h>
#include "RearIdentity.hpp"

namespace orchard::rear {
struct Step { uint16_t address; uint8_t mask, bits; };
static constexpr Step settings[] = {
#include <OV8865Profile.inc>
};

constexpr bool standbyOnly() {
    for (const auto &s:settings) {
        if (!s.mask || (s.bits & ~s.mask) || s.address<0x0300 ||
            (s.address>=0x3d00 && s.address<0x3e00) || s.address>0x5e00) return false;
    }
    return sizeof(settings)/sizeof(*settings)==274 &&
           settings[273].address==0x5e00 && settings[273].mask==255 && settings[273].bits==0x80;
}
static_assert(standbyOnly(), "Rear setup must leave streaming disabled and enable static bars");

enum class Bars { busy, indicator, power, identity, setup, verify, receiver, stream, frame, invalid, shutdown, passed };

template<class Dev>
bool matches(Dev &dev) {
    uint8_t id[3]={};
    return dev.lit() && dev.readID(id) && id[0]==0 && id[1]==0x88 && id[2]==0x65;
}

template<class Dev>
bool selected(Dev &dev,uint16_t reg,uint8_t expected) {
    uint8_t value=0;
    return dev.lit() && dev.readByte(reg,value) && value==expected;
}

// After initial hardware identification, all sensor writes pass through
// the same fixed sequence. No caller supplies an address, mask or value.
template<class Dev>
Bars prepareBars(Dev &dev) {
    if (!matches(dev)) return Bars::identity;
    if (!dev.lit() || !dev.writeByte(0x0103,1)) return Bars::setup;
    dev.wait(5);
    if (!dev.lit() || !dev.writeByte(0x0100,0) || !selected(dev,0x0100,0)) return Bars::setup;
    if (!matches(dev)) return Bars::identity;
    for (const auto &s:settings) {
        uint8_t previous=0;
        if (!dev.lit()) return Bars::indicator;
        if (s.mask!=255 && !dev.readByte(s.address,previous)) return Bars::setup;
        if (!dev.lit() || !dev.writeByte(s.address,(previous & ~s.mask) | s.bits)) return Bars::setup;
    }
    // Standby, 4 lanes, RAW10, lane map, 800x600, HTS/VTS, static pattern.
    constexpr struct { uint16_t reg; uint8_t value; } verify[]={
        {0x0100,0},{0x3018,0x72},{0x3031,0x0a},{0x4850,0x10},{0x4851,0x32},
        {0x3808,3},{0x3809,0x20},{0x380a,2},{0x380b,0x58},{0x380c,4},{0x380d,0xe2},
        {0x380e,2},{0x380f,0x80},{0x5e00,0x80}
    };
    for (auto v:verify) if (!selected(dev,v.reg,v.value)) return Bars::verify;
    return Bars::passed;
}

template<class Dev, class Receiver>
Bars checkBars(Dev &dev,Receiver &rx) {
    if (!dev.idle(Pin::led) || !dev.idle(Pin::clock) || !dev.idle(Pin::reset)) return Bars::busy;
    bool streamAttempted=false;
    auto run=[&]() -> Bars {
        if (!dev.set(Pin::led,true) || !dev.lit()) return Bars::indicator;
        if (!dev.set(Pin::clock,true)) return Bars::power;
        dev.wait(2);
        if (!dev.lit() || !dev.set(Pin::reset,true)) return Bars::power;
        dev.wait(12);
        const Bars ready=prepareBars(dev);
        if (ready!=Bars::passed) return ready;
        if (!dev.lit() || !rx.start()) return Bars::receiver;
        if (!selected(dev,0x5e00,0x80) || !dev.lit()) return Bars::verify;
        streamAttempted=true;
        if (!dev.writeByte(0x0100,1)) return Bars::stream;
        if (!dev.lit() || !rx.collect(dev) || !dev.lit()) return Bars::frame;
        return selected(dev,0x5e00,0x80) ? Bars::passed : Bars::verify;
    };
    const Bars result=run();
    // A failed I2C acknowledgement can still mean streaming started.
    const bool standby=!streamAttempted || dev.writeByte(0x0100,0);
    const bool reset=dev.set(Pin::reset,false);
    dev.wait(1);
    const bool clock=dev.set(Pin::clock,false);
    const bool dark=reset && clock && dev.set(Pin::led,false);
    const bool stopped=rx.stop();
    if (!dark || !stopped) return Bars::shutdown;
    if (!standby) return Bars::stream;
    if (result!=Bars::passed) return result;
    return rx.valid() ? Bars::passed : Bars::invalid;
}
}
