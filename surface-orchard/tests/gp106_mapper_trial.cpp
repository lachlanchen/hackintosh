#include "../gpu/gp106/MapperTrial.hpp"
#include <cassert>
#include <cstring>
#include <initializer_list>
using orchard::Config;
struct Device {
    Config snapshots[5]={{true,0,0},{true,0,0},{true,0,0},{true,0,0},{true,0,0}};
    bool silicon=true, available=true, mapper=true;
    const char *result="training-memory-prepared-and-released";
    unsigned samples=0, opens=0, maps=0, uses=0, closes=0;
    bool identified() { return silicon; }
    Config sample() { assert(samples<5); return snapshots[samples++]; }
    bool open() { ++opens; return available; }
    bool selectMapper() { ++maps; return mapper; }
    const char *exercise() { ++uses; return result; }
    void close() { ++closes; }
};
static void check(Device d,const char *result,unsigned opens,unsigned maps,unsigned uses,unsigned closes) {
    assert(!std::strcmp(orchard::qualifyMemory(d),result));
    assert(d.opens==opens && d.maps==maps && d.uses==uses && d.closes==closes);
}
int main() {
    orchard::MemoryRequest request;
    assert(request.claim() && !request.claim() && !request.claim());
    Device d;
    check(d,d.result,1,1,1,1);
    for (auto &s:d.snapshots) s.command=0x400;
    check(d,d.result,1,1,1,1);
    d={}; d.silicon=false; check(d,"identity-not-confirmed",0,0,0,0);
    for (Config bad : {Config{false,0,0}, {true,4,0}, {true,2,0}, {true,0,-1}, {true,0,3}}) {
        d={}; d.snapshots[0]=bad; check(d,"device-not-quiescent",0,0,0,0);
    }
    d={}; d.available=false; check(d,"provider-busy",1,0,0,0);
    d={}; d.snapshots[1].command=2; check(d,"state-changed-on-open",1,0,0,1);
    d={}; d.mapper=false; check(d,"no-device-specific-mapper",1,1,0,1);
    d={}; d.snapshots[2].power=3; check(d,"state-changed-before-map",1,1,0,1);
    d={}; d.result="unmap-not-confirmed"; check(d,d.result,1,1,1,1);
    d={}; d.snapshots[3].command=4; check(d,"state-changed-during-map",1,1,1,1);
    d={}; d.snapshots[4].command=4; check(d,"final-state-not-confirmed",1,1,1,1);
}
