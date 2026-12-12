#include "RearIdentity.hpp"
#include <cassert>
#include <string>

using namespace orchard::rear;
struct Sensor {
    std::string events;
    char fail=0;
    bool ready=true;
    unsigned char id[3]={0,0x88,0x65};
    unsigned checks=0, loseLight=0;
    bool idle(Pin) { return ready; }
    bool set(Pin p,bool on) {
        char step=(on ? "LCR" : "lcr")[static_cast<int>(p)];
        events+=step;
        return step!=fail;
    }
    void wait(unsigned ms) {
        assert(ms==2 || ms==12 || ms==1);
        events+=(ms==2 ? '2' : ms==12 ? 'T' : '1');
    }
    bool lit() { return ++checks!=loseLight; }
    bool readID(unsigned char (&out)[3]) {
        events+='I';
        for (int i=0;i<3;++i) out[i]=id[i];
        return fail!='I';
    }
};
int main() {
    Sensor dev;
    assert(identify(dev)==Result::identified && dev.events=="LC2RTIr1cl");
    dev={}; dev.ready=false;
    assert(identify(dev)==Result::busy && dev.events.empty());
    for (char c : std::string("LCR")) {
        dev={}; dev.fail=c;
        assert(identify(dev)==Result::power && dev.events.find('I')==std::string::npos);
        assert(dev.events.substr(dev.events.size()-4)=="r1cl");
    }
    for (char c : std::string("rcl")) {
        dev={}; dev.fail=c;
        assert(identify(dev)==Result::shutdown);
        assert(dev.events==(c=='l' ? "LC2RTIr1cl" : "LC2RTIr1c"));
    }
    for (int i=0;i<3;++i) {
        dev={}; dev.id[i]^=1;
        assert(identify(dev)==Result::mismatch && dev.events=="LC2RTIr1cl");
    }
    dev={}; dev.fail='I';
    assert(identify(dev)==Result::bus && dev.events=="LC2RTIr1cl");
    dev={}; dev.loseLight=1;
    assert(identify(dev)==Result::power && dev.events=="LC2RTr1cl");
    dev={}; dev.loseLight=2;
    assert(identify(dev)==Result::power && dev.events=="LC2RTIr1cl");
}
