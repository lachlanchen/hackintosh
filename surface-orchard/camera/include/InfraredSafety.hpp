#pragma once

#include "InfraredIdentity.hpp"

// No sensor writes. The front RGB indicator is shared under the video
// service lock. GPIO readback cannot prove that a lamp is physically visible.
namespace orchard::infrared {
enum class Check { busy, lamp, power, read, unsafe, shutdown, pulse, standby };

template<class Device>
bool quiescent(Device &d) {
    return d.rgbIdle() && d.idle(Pin::clock) && d.idle(Pin::reset);
}

template<class Device>
Check pulseIndicator(Device &d) {
    if (!quiescent(d) || !d.dark()) return Check::busy;
    bool ok=d.indicate(true);
    for (unsigned i=0;ok && i<12;++i) {
        ok=d.lit() && quiescent(d);
        if (ok) d.wait(100);
    }
    ok=ok && d.lit() && quiescent(d);
    if (!d.indicate(false) || !d.dark()) return Check::shutdown;
    return ok ? Check::pulse : Check::lamp;
}

template<class Device>
Check standbyWithIndicator(Device &d) {
    if (!quiescent(d) || !d.dark()) return Check::busy;
    auto guarded=[&]() { return d.lit() && d.rgbIdle(); };
    bool touched=false;
    auto probe=[&]() {
        if (!d.indicate(true) || !guarded() || !quiescent(d)) return Check::lamp;
        touched=true; // A failed write can still have reached the pad.
        if (!d.set(Pin::clock,true)) return Check::power;
        d.wait(2);
        if (!guarded()) return Check::lamp;
        if (!d.set(Pin::reset,true)) return Check::power;
        d.wait(15);
        // Confirm SC_REG5 has all output pads disabled on both sides of MODE_SELECT.
        const struct { unsigned reg; unsigned char expected; } reads[]={
            {0x300a,0x77},{0x300b,0x50},{0x3005,0},{0x0100,0},{0x3005,0}
        };
        for (const auto &v:reads) {
            unsigned char observed=0xff;
            if (!guarded()) return Check::lamp;
            if (!d.read(v.reg,observed)) return Check::read;
            if (observed!=v.expected) return Check::unsafe;
        }
        return guarded() ? Check::standby : Check::lamp;
    };
    auto result=probe();
    if (touched) {
        const bool reset=d.set(Pin::reset,false);
        d.wait(1);
        const bool clock=d.set(Pin::clock,false);
        // Never extinguish the indicator after an uncertain sensor shutdown.
        if (!reset || !clock || !quiescent(d)) return Check::shutdown;
        if (!d.lit()) result=Check::lamp;
    }
    if (!d.indicate(false) || !d.dark()) return Check::shutdown;
    return result;
}
}
