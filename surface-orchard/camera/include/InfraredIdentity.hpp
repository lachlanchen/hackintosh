#pragma once

// OV7251 ID only. No illuminator, image path, sensor writes or variable addresses.
namespace orchard::infrared {
enum class Pin { clock, reset };
enum class Result { busy, power, bus, mismatch, notStandby, shutdown, identified };

template<class Device>
Result identify(Device &d) {
    if (!d.idle(Pin::clock) || !d.idle(Pin::reset)) return Result::busy;
    Result result=Result::power;
    if (d.set(Pin::clock,true)) {
        d.wait(2);
        if (d.set(Pin::reset,true)) {
            d.wait(15);
            unsigned char hi=0,lo=0,mode=0xff;
            if (!d.read(0x300a,hi) || !d.read(0x300b,lo)) result=Result::bus;
            else if (hi!=0x77 || lo!=0x50) result=Result::mismatch;
            else if (!d.read(0x0100,mode)) result=Result::bus;
            else result=mode==0 ? Result::identified : Result::notStandby;
        }
    }
    const bool reset=d.set(Pin::reset,false);
    d.wait(1);
    const bool clock=d.set(Pin::clock,false);
    if (!reset || !clock || !d.idle(Pin::reset) || !d.idle(Pin::clock)) return Result::shutdown;
    return result;
}
}
