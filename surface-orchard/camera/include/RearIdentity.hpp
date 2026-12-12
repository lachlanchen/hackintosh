#pragma once

// Fixed OV8865 identification transaction. No streaming, image buffers,
// actuator access, address scanning or sensor register writes.
namespace orchard::rear {
enum class Result { busy, power, bus, mismatch, shutdown, identified };
enum class Pin { led, clock, reset };

template<class Device>
Result identify(Device &dev) {
    if (!dev.idle(Pin::led) || !dev.idle(Pin::clock) || !dev.idle(Pin::reset))
        return Result::busy;
    Result result=Result::power;
    if (dev.set(Pin::led,true) && dev.set(Pin::clock,true)) {
        dev.wait(2);
        if (dev.set(Pin::reset,true)) {
            dev.wait(12);
            if (dev.lit()) {
                unsigned char id[3]={};
                if (!dev.readID(id)) result=Result::bus;
                else if (dev.lit())
                    result=(id[0]==0 && id[1]==0x88 && id[2]==0x65) ? Result::identified : Result::mismatch;
            }
        }
    }
    // Try both shutdown steps even on a failed startup. Never extinguish
    // the indicator if reset or clock shutdown cannot be confirmed.
    const bool reset=dev.set(Pin::reset,false);
    dev.wait(1);
    const bool clock=dev.set(Pin::clock,false);
    if (!reset || !clock || !dev.set(Pin::led,false)) return Result::shutdown;
    return result;
}
}
