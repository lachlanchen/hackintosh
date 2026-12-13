#pragma once
#include "RearVideoControl.hpp"
#include "RearMeter.hpp"

namespace orchard::rear::meter {
static_assert(sclk/lineClocks==57600 && frameLines==2400 && exposureLines==1152);

// Offline rear-only candidate. Meter only packets already copied from CIO2.
// A partial group or failed acknowledgement ends the session. No retry or
// speculative launch: the caller must run the normal stop and GPIO reset.
template<unsigned mains>
class Control {
    Exposure setting_{};
    uint64_t sequence_=0, stamp_=0, firstAfterChange_=0;
    unsigned settle_=0;
    int trend_=0;
    bool ready_=false;

    struct Controls {
        struct Byte { uint16_t reg; uint8_t value; };
        Byte bytes[5];
        explicit Controls(Exposure s) : bytes{
            {0x3500,0}, {0x3501,uint8_t(s.lines>>4)}, {0x3502,uint8_t((s.lines&15)<<4)},
            {0x3508,uint8_t(s.gain>>8)}, {0x3509,uint8_t(s.gain&255)}
        } {}
    };

    template<class Dev>
    bool confirm(Dev &d) const {
        if (!setting_.valid()) return false;
        const Controls current(setting_);
        for (const auto &b:current.bytes)
            if (!selected(d,b.reg,b.value)) return false;
        return true;
    }
    template<class Dev>
    bool change(Dev &d,Exposure next) {
        if (!next.valid() || !selected(d,0x0100,1) || !selected(d,0x5e00,0) ||
            !selected(d,0x320b,0) || !selected(d,0x3503,0)) return false;
        auto send=[&](uint16_t reg,uint8_t value) { return d.lit() && d.writeByte(reg,value); };
        const Controls controls(next);
        if (!send(0x3208,0)) return false;
        for (const auto &b:controls.bytes)
            if (!send(b.reg,b.value)) return false;
        if (!send(0x3208,0x10) || !send(0x3208,0xa0) || !d.lit()) return false;
        setting_=next;
        settle_=3;
        return true;
    }
public:
    Exposure setting() const { return setting_; }
    template<class Dev>
    bool standby(Dev &d) {
        *this=Control{};
        ready_=selected(d,0x0100,0) && selected(d,0x5e00,0) && matches(d) &&
               selected(d,0x3200,0) && selected(d,0x3201,0x10) && selected(d,0x3503,0) &&
               confirm(d) && d.lit() && d.writeByte(0x320b,0) && selected(d,0x320b,0) &&
               selected(d,0x0100,0);
        return ready_;
    }
    template<class Dev>
    bool observe(Dev &d,const OCRearPacket &frame) {
        if (!ready_) return false;
        ready_=false;
        const auto &h=frame.header;
        if (!d.lit() || h.sequence<=sequence_ || h.hostNS<=stamp_ || h.magic!=OC_REAR_MAGIC ||
            h.version!=OC_REAR_VERSION || h.scene!=1 || h.headerBytes!=sizeof(h) ||
            h.payloadBytes!=OCRearBytes || h.width!=OCRearVideoWidth ||
            h.height!=OCRearVideoHeight || h.stride!=OCRearStride) return false;
        if (h.hostNS-stamp_>250000000) trend_=0;
        sequence_=h.sequence;
        stamp_=h.hostNS;
        if (settle_) {
            // The host stamps the frame before I2C. Start the timer on
            // the first subsequent frame, not at the start of the write.
            if (settle_==3) firstAfterChange_=stamp_;
            if (settle_>1) --settle_;
            else if (stamp_-firstAfterChange_>=80000000) {
                if (!confirm(d)) return false;
                settle_=0;
            }
        } else {
            Exposure next=propose<mains>(setting_,measure(frame));
            const int direction=next.energy()>setting_.energy() ? 1 :
                next.energy()<setting_.energy() ? -1 :
                next.lines!=setting_.lines ? 2 : 0;
            if (direction && direction==trend_) {
                if (!change(d,next)) return false;
                trend_=0;
            } else trend_=direction;
        }
        ready_=d.lit();
        return ready_;
    }
};
}
