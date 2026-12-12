// Exercise FrontLive.hpp with the production receiver and reducer. No IOKit linkage.
#include <cassert>
#include <cstdio>
#include <cstring>
extern "C" {
#include "oc_cio2.h"
uint32_t *live_regs(void);
bool live_released(void);
void live_complete(oc_cio2 *,unsigned,size_t);
}

using UInt8=uint8_t;
using UInt16=uint16_t;
constexpr unsigned kIOPCIConfigBaseAddress0=16,kIODirectionIn=1,kIOReturnSuccess=0;
struct IOService {};
static void IOSleep(unsigned ms) { oc_sleep_us(ms*1000); }
#define OSSafeReleaseNULL(obj) do { if (obj) (obj)->release(); (obj)=nullptr; } while (0)

struct IOMemoryMap {
    bool active=false;
    size_t getLength() const { return 65536; }
    uintptr_t getVirtualAddress() const { assert(active); return (uintptr_t)live_regs(); }
    IOMemoryMap *map() { assert(!active); active=true; return this; }
    void release() { assert(active); active=false; }
};
struct Endpoint {
    bool busy=false;
    bool isOpen() const { return busy; }
    bool isInactive() const { return false; }
    bool open(IOService *) { assert(!busy); busy=true; return true; }
    void close(IOService *) { assert(busy); busy=false; }
};
struct IOPCIDevice : Endpoint {
    IOMemoryMap bar;
    uint16_t power=3, command=0;
    bool findPCICapability(unsigned which,UInt8 *base) { assert(which==1); *base=0x50; return true; }
    uint32_t configRead32(unsigned reg) { assert(!reg); return 0x9d328086; }
    uint16_t &value(unsigned reg) {
        assert(busy && (reg==4 || reg==0x54));
        return reg==4 ? command : power;
    }
    uint16_t configRead16(unsigned reg) { return value(reg); }
    void configWrite16(unsigned reg,uint16_t v) { value(reg)=v; }
    IOMemoryMap *getDeviceMemoryWithRegister(unsigned reg) {
        assert(reg==kIOPCIConfigBaseAddress0); return &bar;
    }
};
struct IODMACommand {
    unsigned synced=0,failAt=0;
    int synchronize(unsigned direction) {
        assert(direction==kIODirectionIn);
        return ++synced==failAt ? -1 : 0;
    }
};
struct Pads {
    enum Pin { led,clk,rst };
    IOMemoryMap *maps[1]{};
    bool pins[3]{};
    bool badReset=false;
    bool map() { return true; }
    bool idle(Pin p) const { return !pins[p]; }
    bool output(Pin p,uint32_t &out) const { out=pins[p]; return true; }
    bool put(Pin p,bool high) {
        if (p==rst && !high && badReset) return false;
        if (p==clk && high) assert(pins[led]);
        if (p==rst && high) assert(pins[led] && pins[clk]);
        if (p==led && !high) assert(!pins[clk] && !pins[rst]);
        pins[p]=high;
        return true;
    }
};
struct Nub : Endpoint {
    bool retained=false;
    unsigned values[65536]{},step=0,failAt=0;
    void release() { assert(retained); retained=false; }
};
static Nub sensor;
static Nub *front() { assert(!sensor.retained); sensor.retained=true; return &sensor; }
static bool configure(Nub *n,unsigned pattern) {
    assert(n->busy && !pattern);
    n->values[0x0100]=0; n->values[0x5e00]=0;
    return ++n->step!=n->failAt;
}
static bool writeReg(Nub *n,uint16_t reg,unsigned size,unsigned v) {
    assert(n->busy && (size==1 || size==2));
    if (++n->step==n->failAt) return false;
    n->values[reg]=v;
    return true;
}
static bool expect(Nub *n,uint16_t reg,unsigned size,unsigned v) {
    assert(n->busy && (size==1 || size==2));
    return ++n->step!=n->failAt && n->values[reg]==v;
}
#include "../camera/kext/FrontLive.hpp"

struct Trial {
    IOService service;
    IOPCIDevice pci;
    IODMACommand dma;
    LiveDevice live;
    const char *start(orchard::Field mode,unsigned failAt=0) {
        assert(live_released() && !sensor.busy && !sensor.retained);
        memset(live_regs(),0,65536);
        sensor.step=0; sensor.failAt=failAt;
        dma.synced=dma.failAt=0;
        auto result=live.begin(&service,&pci,mode);
        if (result) return result;
        auto &c=live.ring;
        assert(live.light() && pci.busy && sensor.busy && sensor.values[0x0100]==1);
        assert(c.running && c.dev->master && !c.dev->quarantine && c.nbuf==8);
        for (unsigned b=0;b<8;++b) {
            c.buf[b].command=&dma;
            if (c.segmented) for (auto &part:c.tail[b]) part.command=&dma;
        }
        return nullptr;
    }
    void complete(unsigned step=0,bool empty=false) {
        auto &c=live.ring;
        auto &mem=c.buf[(c.next_slot+step)%c.nbuf];
        if (!empty) memset(mem.va,0xff,mem.bytes);
        live_complete(&c,step,c.frame_bytes);
    }
    void finish(bool ok=true) {
        assert(live.end(&service)==ok);
        assert(!pci.busy && !pci.bar.active && pci.power==3 && !pci.command);
        assert(!sensor.retained && !sensor.busy && live_released() && !live.dev.master);
        assert(live.light()!=ok && !live.ring.running && !live.pci && !live.map);
    }
};

static OCFrontPacket packet;
static unsigned stream(Trial &t,orchard::Field mode,unsigned w,unsigned h) {
    assert(!t.start(mode));
    unsigned steps=sensor.step;
    auto &c=t.live.ring;
    assert(c.width==w && c.height==h && c.segmented==(w==2560));
    assert(sensor.values[0x3808]==w && sensor.values[0x380a]==h);
    assert(sensor.values[0x3800]*2+w==2624 && sensor.values[0x3802]*2+h==1956);
    assert(sensor.values[0x3804]==sensor.values[0x3800]+w &&
           sensor.values[0x3806]==sensor.values[0x3802]+h);
    assert(sensor.values[0x3814]==0x11 && sensor.values[0x3815]==0x11);
    for (unsigned i=0;i<3;++i) t.complete(i,true);
    uint64_t stamp=0;
    // Cross the ring boundary. In full mode only the first of the four bands is white.
    for (unsigned i=1;i<=10;++i) {
        t.complete(i==1 ? 3 : 0);
        assert(!t.live.next(packet,i));
        assert(oc_front_valid(&packet,sizeof(packet),oc_now_us()*1000,i-1,stamp));
        stamp=packet.header.hostNS;
        assert(!t.live.warmup && c.frames==i && c.next_slot==(i+3)%8);
        assert(t.dma.synced==i*(c.segmented ? 4 : 1));
        for (unsigned y=0;y<480;++y) {
            const uint8_t *row=packet.raw+y*OCFrontStride;
            unsigned expected=c.segmented && y>=120 ? 0 : 1023;
            assert(oc_bar_sample(row,0)==expected && oc_bar_sample(row,639)==expected);
        }
    }
    t.finish();
    return steps;
}

int main() {
    using orchard::Field;
    Trial t;
    unsigned steps=stream(t,Field::standard,640,480);
    assert(steps && stream(t,Field::wide,1280,960)==steps && stream(t,Field::full,2560,1920)==steps);
    for (unsigned i=1;i<=steps;++i) {
        assert(t.start(Field::wide,i) && sensor.step>=i);
        t.finish();
    }
    for (unsigned part=1;part<=4;++part) {
        assert(!t.start(Field::full));
        for (unsigned i=0;i<4;++i) t.complete(i,true);
        t.dma.failAt=part;
        assert(!strcmp(t.live.next(packet,1),"native input sync failed") && t.dma.synced==part);
        t.finish();
    }
    assert(!t.start(Field::wide));
    for (unsigned i=0;i<4;++i) t.complete(i,true);
    assert(!strcmp(t.live.next(packet,1),"empty raw payload"));
    t.finish();
    assert(!t.start(Field::wide));
    live_complete(&t.live.ring,0,t.live.ring.frame_bytes+1);
    assert(!strcmp(t.live.next(packet,1),"oversized frame") && !t.dma.synced);
    t.finish();
    assert(!t.start(Field::wide));
    t.live.pads.pins[Pads::led]=false;
    assert(!strcmp(t.live.next(packet,1),"indicator or sensor lost") && !t.dma.synced);
    t.finish();
    assert(!t.start(Field::wide));
    t.live.pads.badReset=true;
    t.finish(false);
    printf("Simulated live capture: three unbinned modes, %u setup faults, four sync faults, "
           "empty/oversized frames, indicator loss and unconfirmed shutdown passed.\n",steps);
}
