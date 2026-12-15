// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "InfraredSafety.hpp"
#include "oc_ir_readback.h"

namespace orchard::infrared {
// Private fixed build. No register data or requests are supplied by the caller.
struct Setting { uint16_t address; uint8_t value; };
static constexpr Setting vga[] = {
#include <OV7251Standby.inc>
};
static constexpr Setting clocks[] = {
    {0x30b4,4},{0x30b3,133},{0x30b1,1},{0x30b0,10},{0x30b5,5},
    {0x3098,4},{0x3099,50},{0x309d,0},{0x309a,5},{0x309b,4}
};
static constexpr Setting controls[] = {
    {0x3500,0},{0x3501,0x1f},{0x3502,0x80}, // 504 lines
    {0x350a,0},{0x350b,16}
};
// OV7251 table 7-18. Keep the pixel-order bits, changing bit 7 only.
static constexpr uint8_t preIspReset=0x0c, preIspBars=preIspReset|0x80;

constexpr bool standbyTable() {
    uint32_t hash=2166136261u;
    for (auto s:vga) {
        if (s.address<0x3012 || s.address>0x5001 || (s.address>>8)==0x3b ||
            (s.address>>8)==0x3d) return false;
        hash=(hash^(s.address>>8))*16777619u;
        hash=(hash^(s.address&0xffu))*16777619u;
        hash=(hash^s.value)*16777619u;
    }
    return sizeof(vga)/sizeof(*vga)==105 && hash==0xa9061848u;
}
static_assert(standbyTable(), "Fixed filtered VGA mode required");

enum class Pattern { busy, indicator, power, identity, reference, setup, readback, receiver,
                     stream, frame, invalid, shutdown, passed };

template<class Device>
bool guarded(Device &d) {
    return d.inTime() && d.lit() && d.rgbIdle();
}

template<class Device>
int observed(void *context, uint16_t address) {
    Device &d=*static_cast<Device *>(context);
    uint8_t value=0;
    return guarded(d) && d.read(address,value) && guarded(d) ? int(value) : -1;
}

template<class Device>
bool checked(Device &d,bool streaming) {
    return oc_ir_check_mode(observed<Device>,&d,30,504,streaming) &&
           observed<Device>(&d,0x350a)==0 && observed<Device>(&d,0x350b)==16 &&
           observed<Device>(&d,0x5e00)==(d.passive() ? preIspReset : preIspBars) &&
           oc_ir_output_state(observed<Device>,&d,streaming);
}

template<class Device>
Pattern configure(Device &d) {
    auto id=[&]() {
        return observed<Device>(&d,0x300a)==0x77 && observed<Device>(&d,0x300b)==0x50 &&
               oc_ir_output_state(observed<Device>,&d,false);
    };
    auto put=[&](Setting s) {
        return guarded(d) && d.write(s.address,s.value) && guarded(d);
    };
    if (!id()) return Pattern::identity;
    if (!put({0x0103,1})) return Pattern::setup;
    d.wait(5);
    if (!id()) return Pattern::identity;
    if (observed<Device>(&d,0x5e00)!=preIspReset || !oc_ir_passive_reference(observed<Device>,&d) ||
        !oc_ir_output_state(observed<Device>,&d,false)) return Pattern::reference;
    if (!put({0x303b,2})) return Pattern::setup;
    for (auto s:clocks) if (!put(s)) return Pattern::setup;
    if (!oc_ir_output_state(observed<Device>,&d,false)) return Pattern::readback;
    for (auto s:vga) if (!put(s)) return Pattern::setup;
    for (auto s:controls) if (!put(s)) return Pattern::setup;
    if (observed<Device>(&d,0x5e00)!=preIspReset) return Pattern::readback;
    if (!d.passive() && !put({0x5e00,preIspBars})) return Pattern::setup;
    return checked(d,false) ? Pattern::passed : Pattern::readback;
}

// Only the owner of both nubs, the white indicator and an idle private
// receiver may call this, after independent white-light and standby checks.
template<class Device,class Receiver>
Pattern patternTrial(Device &d,Receiver &rx) {
    if (!quiescent(d) || !d.dark() || !d.inTime()) return Pattern::busy;
    bool power=false,receiver=false,stream=false;
    auto run=[&]() {
        if (!d.indicate(true) || !guarded(d) || !quiescent(d)) return Pattern::indicator;
        power=true;
        if (!d.set(Pin::clock,true)) return Pattern::power;
        d.wait(2);
        if (!guarded(d) || !d.set(Pin::reset,true)) return Pattern::power;
        d.wait(15);
        const Pattern status=configure(d);
        if (status!=Pattern::passed) return status;
        if (!guarded(d)) return Pattern::indicator;
        receiver=true;
        if (!rx.start()) return Pattern::receiver;
        if (!checked(d,false) || !guarded(d)) return Pattern::readback;
        if (!rx.ready()) return Pattern::receiver;
        stream=true; // Failure to acknowledge can still mean streaming.
        if (!d.write(0x0100,1)) return Pattern::stream;
        if (!checked(d,true)) return Pattern::readback;
        if (!rx.ready()) return Pattern::receiver;
        if (!guarded(d) || !rx.collect(d) || !guarded(d)) return Pattern::frame;
        if (!rx.ready()) return Pattern::receiver;
        return checked(d,true) ? Pattern::passed : Pattern::readback;
    };
    const Pattern result=run();
    // Never wait on I2C if the indicator or deadline was lost. Drive reset
    // and stop the receiver independently of all previous return values.
    const bool standby=!stream || (guarded(d) && d.write(0x0100,0) &&
                                  oc_ir_output_state(observed<Device>,&d,false));
    const bool reset=!power || d.set(Pin::reset,false);
    if (power) d.wait(1);
    const bool clock=!power || d.set(Pin::clock,false);
    const bool stopped=!receiver || rx.stop();
    if (!reset || !clock || !stopped || (power && !quiescent(d))) return Pattern::shutdown;
    const bool indicated=d.lit();
    if (!d.indicate(false) || !d.dark()) return Pattern::shutdown;
    if (!indicated) return Pattern::indicator;
    if (!standby) return Pattern::stream;
    if (result!=Pattern::passed) return result;
    return rx.valid() ? Pattern::passed : Pattern::invalid;
}
}
