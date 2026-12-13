// SPDX-License-Identifier: GPL-2.0-only
#include "InfraredPattern.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace orchard::infrared;
namespace {
struct Sensor {
    uint8_t reg[65536]{};
    unsigned calls=0,fail=0,off=0,reads=0,writes=0,corrupt=0,mask=0,stops=0;
    bool light=false,clk=false,rst=false,posted=false,running=false;
    bool expired=false,loseLight=false,busy=false;
    Sensor() { defaults(); }
    void defaults() {
        std::memset(reg,0,sizeof(reg));
        reg[0x300a]=0x77;
        reg[0x300b]=0x50;
        reg[0x3b81]=0xa5;
    }
    bool ok() { return ++calls!=fail; }
    bool inTime() { return ok() && !expired; }
    bool dark() { return ok() && !light; }
    bool lit() { return ok() && light; }
    bool rgbIdle() { return ok() && !busy; }
    bool idle(Pin p) { return ok() && !(p==Pin::clock ? clk : rst); }
    bool indicate(bool high) {
        assert(!rst && !clk && !running && !reg[0x0100]);
        const bool ack=ok();
        if (ack || posted) light=high;
        return ack;
    }
    bool set(Pin p,bool high) {
        assert(!high || (light && !expired && !busy));
        if (high) assert(p==Pin::clock ? !rst && !clk : clk && !rst);
        else assert(++off==(p==Pin::clock ? 2u : 1u));
        const bool ack=ok();
        if (ack || posted) {
            (p==Pin::clock ? clk : rst)=high;
            if (p==Pin::reset && !high) reg[0x0100]=0;
        }
        return ack;
    }
    void wait(unsigned ms) { assert(ms && ms<=15); }
    void protectedAccess() {
        assert(!expired && !busy && light && clk && rst && !reg[0x3005]);
        assert(!reg[0x0100] || (running && reg[0x5e00]==0x80));
    }
    bool read(uint16_t k,uint8_t &v) {
        protectedAccess();
        ++reads;
        v=reg[k]^(reads==corrupt ? mask : 0);
        return ok();
    }
    bool write(uint16_t k,uint8_t v) {
        protectedAccess();
        ++writes;
        assert(k!=0x3005 && k>>8!=0x3b && k>>8!=0x3d);
        if (reg[0x0100]) assert(k==0x0100 && v==0);
        if (k==0x0100 && v) assert(v==1 && running && reg[0x5e00]==0x80);
        const bool ack=ok();
        if (ack || posted) {
            if (k==0x0103) defaults();
            else reg[k]=v;
        }
        return ack;
    }
};
struct Receiver {
    Sensor &s;
    bool start() {
        s.protectedAccess();
        assert(!s.running && !s.reg[0x0100] && s.reg[0x5e00]==0x80);
        const bool ack=s.ok();
        if (ack || s.posted) s.running=true;
        return ack;
    }
    bool collect(Sensor &d) {
        assert(&d==&s && s.running && s.reg[0x0100]==1);
        s.protectedAccess();
        if (s.loseLight) s.light=false;
        return s.ok();
    }
    bool stop() {
        assert(++s.stops==1 && (s.light || s.loseLight));
        const bool ack=s.ok();
        if (ack || s.posted) s.running=false;
        return ack;
    }
    bool valid() {
        assert(!s.running && !s.light && !s.clk && !s.rst && !s.reg[0x0100]);
        return s.ok();
    }
};
Pattern attempt(Sensor &s) {
    Receiver rx{s};
    const auto status=patternTrial(s,rx);
    if (status!=Pattern::shutdown)
        assert(!s.clk && !s.rst && !s.running && !s.light && !s.reg[0x0100]);
    if (s.running || s.clk || s.rst) assert(s.light);
    return status;
}
}

int main() {
    Sensor good;
    assert(attempt(good)==Pattern::passed && good.stops==1 && good.off==2);
    assert(good.writes==125 && good.reads>140);
    for (unsigned i=1;i<=good.calls;++i) {
        for (unsigned posted=0;posted<2;++posted) {
            Sensor d;
            d.fail=i;
            d.posted=posted;
            assert(attempt(d)!=Pattern::passed);
        }
    }
    for (unsigned i=1;i<=good.reads;++i) for (unsigned bit=0;bit<8;++bit) {
        Sensor d;
        d.corrupt=i;
        d.mask=1u<<bit;
        assert(attempt(d)!=Pattern::passed);
    }
    Sensor busy,expired,lost;
    busy.busy=true;
    expired.expired=true;
    lost.loseLight=true;
    assert(attempt(busy)==Pattern::busy && !busy.writes);
    assert(attempt(expired)==Pattern::busy && !expired.writes);
    assert(attempt(lost)==Pattern::indicator && lost.stops==1 && lost.off==2);
    std::printf("OV7251 pattern: %u fixed writes, %u reads; %u faults, %u read-bit changes rejected. No hardware.\n",
                good.writes,good.reads,2*good.calls,good.reads*8);
}
