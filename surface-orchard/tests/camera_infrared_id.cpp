#include "InfraredIdentity.hpp"
#include <cassert>
#include <cstdio>

using namespace orchard::infrared;

struct Sim {
    bool clk=false,rst=false,bad=false,stream=false;
    unsigned step=0,fail=0,reads=0,off=0;
    bool idle(Pin p) {
        return ++step!=fail && !(p==Pin::clock ? clk : rst);
    }
    bool set(Pin p,bool high) {
        if (high && p==Pin::reset) assert(clk);
        if (!high) {
            assert((off==0 && p==Pin::reset) || (off==1 && p==Pin::clock));
            ++off;
        }
        if (++step==fail) return false;
        (p==Pin::clock ? clk : rst)=high;
        return true;
    }
    bool read(unsigned addr,unsigned char &out) {
        assert(clk && rst && reads<3);
        constexpr unsigned sequence[]={0x300a,0x300b,0x0100};
        assert(sequence[reads++]==addr);
        if (++step==fail) return false;
        out=addr==0x300a ? 0x77 : addr==0x300b ? (bad ? 0x51 : 0x50) : stream;
        return true;
    }
    void wait(unsigned ms) { assert(ms==1 || ms==2 || ms==15); }
};

int main() {
    Sim ok;
    assert(identify(ok)==Result::identified && ok.reads==3 && ok.off==2 && !ok.clk && !ok.rst);
    for (unsigned i=1;i<=ok.step;++i) {
        Sim sim;
        sim.fail=i;
        auto rc=identify(sim);
        assert(rc!=Result::identified);
        if (i<=2) assert(rc==Result::busy && !sim.off && !sim.reads);
        else assert(sim.off==2 && (rc==Result::shutdown || (!sim.clk && !sim.rst)));
    }
    Sim other;
    other.bad=true;
    assert(identify(other)==Result::mismatch && other.reads==2 && other.off==2);
    Sim active;
    active.stream=true;
    assert(identify(active)==Result::notStandby && active.off==2);
    Sim busy;
    busy.rst=true;
    assert(identify(busy)==Result::busy && !busy.off && !busy.reads && busy.rst);
    printf("OV7251 standby ID simulation, %u injected failures. No images.\n",ok.step);
}
