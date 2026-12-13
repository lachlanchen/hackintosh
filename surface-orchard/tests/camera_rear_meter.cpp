#include "RearExposure.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cmath>
using namespace orchard::rear::meter;

static OCRearPacket frame;

static void paint(unsigned center,unsigned edge) {
    std::memset(frame.raw,0,sizeof(frame.raw));
    for (unsigned y=10;y<600;y+=20) {
        for (unsigned x=10;x<800;x+=20) {
            unsigned green=(x>=200 && x<600 && y>=150 && y<450 ? center : edge)+64;
            assert(green<=1023);
            for (unsigned i=0;i<4;++i) {
                const unsigned color=(i==1 || i==2) ? green : (i==0 ? 17 : 1015);
                const unsigned col=x+(i&1), row=y+i/2;
                auto *group=frame.raw+row*1024+col/25*32;
                const unsigned bit=(col%25)*10;
                for (unsigned k=0;k<10;++k)
                    group[(bit+k)/8]|=((color>>k)&1)<<((bit+k)%8);
                group[31]|=0xfc;
            }
        }
    }
}

// Simulate the group buffer separately from the visible registers. NACKs
// can arrive after the sensor has acted on a write, including launch.
struct Sensor {
    std::array<uint8_t,0x6000> regs{},shadow{};
    unsigned ops=0,failed=0,lights=0,dark=0,launches=0,group=0,pending=0,corrupt=0;
    bool lit() { return ++lights!=dark; }
    bool readID(uint8_t (&id)[3]) {
        id[0]=0; id[1]=0x88; id[2]=0x65;
        return ++ops!=failed;
    }
    Sensor() {
        regs[0x3501]=0x48; regs[0x3508]=1;
        regs[0x3201]=0x10; regs[0x320b]=0x11;
    }
    bool readByte(uint16_t addr,uint8_t &value) {
        assert(!group);
        value=regs.at(addr)^(corrupt==addr);
        return ++ops!=failed;
    }
    bool writeByte(uint16_t addr,uint8_t value) {
        assert(!pending);
        if (addr==0x320b) {
            assert(!regs[0x0100] && !value && !group);
            regs[addr]=value;
        } else {
            static const unsigned writes[]={0x3208,0x3500,0x3501,0x3502,0x3508,0x3509,0x3208,0x3208};
            assert(regs[0x0100]==1 && !regs[0x320b] && addr==writes[group]);
            if (!group) assert(!value);
            else if (group==6) assert(value==0x10);
            else if (group==7) {
                assert(value==0xa0);
                pending=2;
                ++launches;
            } else shadow.at(addr)=value;
            group=(group+1)%8;
        }
        return ++ops!=failed;
    }
    Exposure applied() const {
        return {unsigned(regs[0x3501])*16u+(regs[0x3502]>>4),
                unsigned(regs[0x3508])*256u+regs[0x3509]};
    }
    void tick(unsigned seq) {
        if (pending && !--pending)
            for (unsigned reg:{0x3500u,0x3501u,0x3502u,0x3508u,0x3509u}) regs[reg]=shadow[reg];
        assert(!regs[0x3500] && !(regs[0x3502]&15));
        frame.header={OC_REAR_MAGIC,OC_REAR_VERSION,sizeof(frame.header),800,600,1024,OCRearBytes,
                      1,seq,seq*41666667ull};
    }
};

template<unsigned hz>
static void simulation() {
    constexpr unsigned period=57600/(2*hz);
    for (unsigned e=0;e<600000;++e) {
        const auto setting=choose<hz>(e);
        assert(setting.valid() && setting.lines<=period*2);
        if (setting.lines>=period) assert(setting.lines%period==0);
        if (e>=24*128 && e<=period*2*512) {
            assert(setting.energy()<=e+setting.lines/2 && e<=setting.energy()+setting.lines/2);
        }
    }
    assert(choose<hz>(UINT32_MAX).energy()==period*2*512);
    // Idealized 100/120 Hz sinusoidal source. Integrate over shutter time.
    auto ripple=[](unsigned lines) {
        const double x=std::acos(-1.)*lines*(2*hz)/57600.;
        return std::abs(std::sin(x)/x);
    };
    assert(ripple(choose<hz>(1152*256).lines)<1e-10);
    if (hz==60) assert(ripple(1152)>.12);
    Sensor d;
    Control<hz> c;
    assert(c.standby(d));
    d.regs[0x0100]=1;
    unsigned seq=0;
    auto run=[&](unsigned reference,unsigned frames) {
        unsigned level=0;
        for (unsigned i=0;i<frames;++i) {
            d.tick(++seq);
            auto set=d.applied();
            assert(set.valid());
            level=unsigned((uint64_t{reference}*set.energy()+147456)/(1152*256));
            if (level>959) level=959;
            paint(level,level);
            assert(c.observe(d,frame));
        }
        return level;
    };
    unsigned changes=0;
    for (unsigned reference:{184u,8192u,300u,125u,768u,4096u,140u,184u}) {
        auto level=run(reference,72);
        assert(level>=164 && level<=204);
        auto before=d.launches;
        assert(run(reference,12)==level && before==d.launches);
        changes=before;
    }
    assert(changes && changes<70);
    auto before=d.launches;
    run(4000,1);
    run(184,6);
    assert(d.launches==before);
    assert(run(1,60)<5 && d.applied().energy()==period*2*512);
    assert(run(100000,96)==959 && d.applied().energy()==24*128);
    std::printf("Rear %u Hz: 600000 settings, 8 lighting stages (%u adjustments), flash, both limits.\n",
                hz,changes);
}

static void timing() {
    Sensor d;
    Control<50> c;
    assert(c.standby(d));
    d.regs[0x0100]=1;
    d.tick(1);
    assert(c.observe(d,frame));
    d.tick(10);
    assert(c.observe(d,frame) && !d.launches); // long gap cancels trend
    d.tick(11);
    assert(c.observe(d,frame) && d.launches==1);
    const auto ops=d.ops;
    for (unsigned i=12;i<=20;++i) {
        d.tick(i);
        frame.header.hostNS=500000000+(i-12)*1000000;
        assert(c.observe(d,frame) && d.ops==ops);
    }
    d.tick(21);
    assert(c.observe(d,frame) && d.ops==ops+5 && d.launches==1);
    assert(!c.observe(d,frame)); // duplicate cannot touch I2C
    d.tick(22);
    assert(!c.observe(d,frame) && d.ops==ops+5);
}

static bool sequence(Sensor &d) {
    Control<50> c;
    if (!c.standby(d)) return false;
    d.regs[0x0100]=1;
    for (unsigned i=1;i<=5;++i) {
        d.tick(i);
        if (!c.observe(d,frame)) {
            unsigned ops=d.ops;
            d.tick(i+1);
            assert(!c.observe(d,frame) && d.ops==ops);
            return false;
        }
    }
    return true;
}

int main() {
    for (unsigned value=0;value<=959;++value) {
        paint(value,value);
        const auto light=measure(frame);
        assert(light.count==1800 && light.mean==(value>768 ? 768 : value));
        assert(light.highlights==(value>=912 ? 1800 : 0));
    }
    paint(400,100);
    assert(measure(frame).mean==250);
    simulation<50>();
    simulation<60>();
    paint(959,959);
    timing();
    Sensor base;
    assert(sequence(base) && base.launches==1);
    for (unsigned i=1;i<=base.ops;++i) {
        Sensor fault;
        fault.failed=i;
        assert(!sequence(fault) && fault.ops==i && fault.launches<=1);
    }
    for (unsigned i=1;i<=base.lights;++i) {
        Sensor fault;
        fault.dark=i;
        assert(!sequence(fault) && fault.launches<=1);
    }
    for (unsigned reg:{0x3500u,0x3501u,0x3502u,0x3508u,0x3509u}) {
        Sensor d;
        Control<50> c;
        assert(c.standby(d));
        d.regs[0x0100]=1;
        for (unsigned i=1;i<=5;++i) {
            d.tick(i);
            if (i==5) d.corrupt=reg;
            assert(c.observe(d,frame)==(i!=5));
        }
    }
    std::printf("Rear light meter: 960 RAW10 levels, %u I2C faults, %u light faults, 5 late mismatches.\n",
                base.ops,base.lights);
}
