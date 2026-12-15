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
    bool preview=false;
    bool passive() const { return preview; }
    uint8_t mode() const { return preview ? preIspReset : preIspBars; }
    bool expired=false,loseLight=false,busy=false;
    uint16_t resetAddress=0;
    uint8_t resetValue=0;
    uint8_t prePattern=0x0c;
    Sensor() { defaults(); }
    void defaults() {
        std::memset(reg,0,sizeof(reg));
        reg[0x300a]=0x77;
        reg[0x300b]=0x50;
        reg[0x3b81]=0xa5;
        reg[0x5e00]=0x0c;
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
        assert(!reg[0x0100] || (running && reg[0x5e00]==mode()));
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
        if (k==0x0100 && v) assert(v==1 && running && reg[0x5e00]==mode());
        if (k==0x5e00) assert(!preview && v==0x8c && (v^reg[k])==0x80 && !running);
        const bool ack=ok();
        if (ack || posted) {
            if (k==0x0103) {
                assert(writes==1 && v==1);
                defaults();
                if (resetAddress) reg[resetAddress]=resetValue;
            } else reg[k]=v;
            if (k==0x350b && prePattern!=0x0c) reg[0x5e00]=prePattern;
        }
        return ack;
    }
};
struct Receiver {
    Sensor &s;
    bool start() {
        s.protectedAccess();
        assert(!s.running && !s.reg[0x0100] && s.reg[0x5e00]==s.mode());
        const bool ack=s.ok();
        if (ack || s.posted) s.running=true;
        return ack;
    }
    bool ready() {
        assert(s.running && s.light && s.clk && s.rst);
        return s.ok();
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
    Sensor scene;
    scene.preview=true;
    assert(attempt(scene)==Pattern::passed && scene.stops==1 && scene.off==2 && scene.writes==124);
    for (unsigned i=1;i<=scene.calls;++i) for (unsigned posted=0;posted<2;++posted) {
        Sensor d;
        d.preview=true;
        d.fail=i;
        d.posted=posted;
        assert(attempt(d)!=Pattern::passed);
    }
    for (unsigned i=1;i<=scene.reads;++i) for (unsigned bit=0;bit<8;++bit) {
        Sensor d;
        d.preview=true;
        d.corrupt=i;
        d.mask=1u<<bit;
        assert(attempt(d)!=Pattern::passed);
    }
    Sensor unlit;
    unlit.preview=true;
    unlit.loseLight=true;
    assert(attempt(unlit)==Pattern::indicator && unlit.off==2 && unlit.stops==1);
    std::printf("OV7251 passive: %u fixed writes, %u faults, %u read-bit changes rejected. No hardware.\n",
                scene.writes,scene.calls*2,scene.reads*8);
    Sensor good;
    assert(attempt(good)==Pattern::passed && good.stops==1 && good.off==2);
    assert(good.writes==125 && good.reads>140);
    const uint16_t passive[]={0x3b81,0x3b8c,0x3b8d,0x5e00};
    unsigned mismatches=0;
    for (auto address:passive) for (unsigned v=0;v<=255;++v) {
        Sensor d;
        if (d.reg[address]==v) continue;
        d.resetAddress=address;
        d.resetValue=uint8_t(v);
        assert(attempt(d)==Pattern::reference && d.writes==1 && d.off==2 && !d.stops);
        ++mismatches;
    }
    assert(mismatches==1020);
    for (unsigned v=0;v<=255;++v) {
        if (v==0x0c) continue;
        Sensor d;
        d.prePattern=uint8_t(v);
        assert(attempt(d)==Pattern::readback && d.writes==good.writes-3 && !d.stops && d.off==2);
    }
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
    std::printf("OV7251 pattern: %u fixed writes, %u reads; %u reset and 255 pre-pattern mismatches, %u faults, %u read-bit changes rejected. No hardware.\n",
                good.writes,good.reads,mismatches,2*good.calls,good.reads*8);
}
