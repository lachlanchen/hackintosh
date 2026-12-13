#include "InfraredSafety.hpp"
#include <cassert>
#include <cstdio>

using namespace orchard::infrared;

struct Fixture {
    bool light=false,clk=false,rst=false,posted=false;
    unsigned calls=0,fail=0,corrupt=0,reads=0,on=0,off=0,millis=0;
    bool ok() { return ++calls!=fail; }
    bool rgbIdle() { return ok(); }
    bool idle(Pin p) { return ok() && !(p==Pin::clock ? clk : rst); }
    bool lit() { return ok() && light; }
    bool dark() { return ok() && !light; }
    bool indicate(bool high) {
        assert(!clk && !rst);
        bool valid=ok();
        if (valid || posted) light=high;
        return valid;
    }
    bool set(Pin pin,bool high) {
        assert(light);
        if (high) {
            assert(pin==Pin::clock ? !on : (clk && on==1));
            ++on;
        } else {
            assert(pin==Pin::reset ? !off : off==1);
            ++off;
        }
        bool valid=ok();
        if (valid || posted) (pin==Pin::clock ? clk : rst)=high;
        return valid;
    }
    bool read(unsigned reg,unsigned char &value) {
        constexpr unsigned regs[]={0x300a,0x300b,0x3005,0x0100,0x3005};
        constexpr unsigned char values[]={0x77,0x50,0,0,0};
        assert(light && clk && rst && reads<5 && regs[reads]==reg);
        value=values[reads];
        if (++reads==corrupt) value^=8;
        return ok();
    }
    void wait(unsigned ms) {
        assert(light && (ms==100 || ms==1 || ms==2 || ms==15));
        millis+=ms;
    }
};

int main() {
    unsigned rejected=0;
    for (unsigned probe=0;probe<2;++probe) {
        const auto action=probe ? standbyWithIndicator<Fixture> : pulseIndicator<Fixture>;
        Fixture ok;
        assert(action(ok)==(probe ? Check::standby : Check::pulse));
        assert(!ok.clk && !ok.rst && !ok.light && ok.millis==(probe ? 18 : 1200));
        assert(ok.reads==(probe ? 5 : 0) && ok.on==(probe ? 2 : 0) && ok.on==ok.off);
        for (unsigned fail=1;fail<=ok.calls;++fail) for (unsigned posted=0;posted<2;++posted) {
            Fixture d;
            d.fail=fail;
            d.posted=posted;
            const auto r=action(d);
            assert(r!=Check::standby && r!=Check::pulse);
            if (r!=Check::shutdown) assert(!d.clk && !d.rst && !d.light);
            if (d.clk || d.rst) assert(d.light);
            if (d.on) assert(probe && d.off==2);
            if (!probe) assert(!d.reads && !d.off);
            ++rejected;
        }
        for (unsigned busy=1;busy<8;++busy) {
            Fixture d;
            d.clk=busy&1; d.rst=busy&2; d.light=busy&4;
            assert(action(d)==Check::busy && !d.on && !d.off && !d.reads);
            assert((d.clk+2*d.rst+4*d.light)==int(busy));
        }
    }
    for (unsigned i=1;i<=5;++i) {
        Fixture d;
        d.corrupt=i;
        assert(standbyWithIndicator(d)==Check::unsafe);
        assert(d.reads==i && !d.light && !d.clk && !d.rst);
    }
    printf("IR guard: %u injected faults rejected, 14 busy states, 5 bad reads. No hardware.\n",rejected);
}
