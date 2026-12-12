#pragma once
// Fixed CAMF sensor and receiver sequence shared by two distinct trial personalities.
#include <IOKit/IOUserClient.h>
#include <IOKit/IOLib.h>
#include <IOKit/pci/IOPCIDevice.h>
#include "FrontPads.hpp"
#include "OrchardOV5693Table.h"
#include "VoodooSerial/VoodooSerial/VoodooI2C/VoodooI2CDevice/VoodooI2CDeviceNub.hpp"
extern "C" {
#include "oc_cio2.h"
}

namespace {
using Nub = VoodooI2CDeviceNub;
Nub *front()
{
    OSDictionary *m = IOService::serviceMatching("VoodooI2CDeviceNub");
    if (!m) return nullptr;
    OSIterator *it = IOService::getMatchingServices(m);
    m->release();
    if (!it) return nullptr;
    Nub *found = nullptr;
    while (auto obj = it->getNextObject()) {
        auto n = OSDynamicCast(VoodooI2CDeviceNub,obj);
        if (!n || n->isInactive() || strcmp(n->getName(),"CAMF")) continue;
        auto id = OSDynamicCast(OSData,n->getProperty("compatible"));
        IOService *p = n;
        while (p && !OSDynamicCast(IOPCIDevice,p)) p = p->getProvider();
        if (!id || !id->isEqualTo("INT33BE",sizeof("INT33BE")) || !p ||
            static_cast<IOPCIDevice *>(p)->configRead32(0)!=0x9d628086) continue;
        if (found) { OSSafeReleaseNULL(found); break; }
        found=n; n->retain();
    }
    it->release(); return found;
}

bool writeReg(Nub *n, uint16_t reg, unsigned len, unsigned val)
{
    UInt8 msg[5]={UInt8(reg>>8),UInt8(reg)};
    for (unsigned i=0;i<len;++i) msg[2+i]=UInt8(val>>(8*(len-1-i)));
    return n->writeI2C(msg,UInt16(2+len))==kIOReturnSuccess;
}
bool expect(Nub *n,uint16_t reg,unsigned len,unsigned val)
{
    UInt8 addr[]={UInt8(reg>>8),UInt8(reg)}, data[2]={};
    if (len>sizeof(data) || n->writeReadI2C(addr,2,data,UInt16(len))!=kIOReturnSuccess) return false;
    return (len==2 ? (unsigned(data[0])<<8)|data[1] : unsigned(data[0]))==val;
}
constexpr unsigned width=1296, height=972;
bool configure(Nub *n,uint8_t pattern)
{
    if (!expect(n,0x300a,2,0x5690) || !writeReg(n,0x0103,1,1)) return false;
    IOSleep(5);
    for (auto &r:global_regs) if (!writeReg(n,r.reg,1,r.val)) return false;
    static constexpr struct { uint16_t reg; uint8_t len; unsigned val; } mode[]={
        {0x3800,2,16},{0x3802,2,6},{0x3804,2,2608},{0x3806,2,1950},
        {0x3810,2,0},{0x3812,2,0},{0x3808,2,width},{0x380a,2,height},
        {0x380c,2,2688},{0x380e,2,2078},{0x3814,1,0x31},{0x3815,1,0x31},
        {0x3820,1,0x43},{0x3821,1,0x1f},{0x3500,3,0x4000},{0x350a,2,0x80},
        {0x3400,2,1024},{0x3402,2,1024},{0x3404,2,1024}
    };
    for (auto &r:mode) if (!writeReg(n,r.reg,r.len,r.val)) return false;
    return writeReg(n,0x5e00,1,pattern) && expect(n,0x0100,1,0) && expect(n,0x3808,2,width) &&
           expect(n,0x380a,2,height) && expect(n,0x5e00,1,pattern);
}

template<class Output>
const char *captureFront(IOPCIDevice *pci,Nub *n,bool crop,bool &offline,Output &out) {
    UInt8 cap=0;
    if (!pci->findPCICapability(1,&cap) || cap<0x40 || cap>0xf8) return "missing PCI power capability";
    auto pm=pci->configRead16(cap+4), cmd=pci->configRead16(4);
    if (pm==0xffff || cmd==0xffff || (cmd & 4)) return "PCI state not idle";
    auto bar=pci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    if (!bar || bar->getLength()!=65536) return "unexpected CIO2 BAR";
    IOMemoryMap *map=bar->map();
    if (!map || map->getLength()!=65536) { OSSafeReleaseNULL(map); return "CIO2 mapping unavailable"; }
    oc_dev d{}; d.pci=pci;
    d.reg[0]=reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
    auto ring=static_cast<oc_cio2 *>(IOMallocZero(sizeof(oc_cio2)));
    if (!ring) { map->release(); return "no ring storage"; }
    Pads pads; bool pins=false, receiver=false, resumed=false;
    uint32_t idleState=0;
    oc_cio2_frame frame{};
#ifdef ORCHARD_VIDEO_BURST
    oc_cio2_frame extra[OCFrontCount]{};
#endif
    bool complete=false;
    const unsigned w=crop?640:width, h=crop?480:height;
    if (pm&3) { pci->configWrite16(cap+4,pm & ~0x8003u); IOSleep(10); }
    const char *result="CIO2 not in D0";
    if (pci->configRead16(cap+4)&3) goto done;
    pci->configWrite16(4,cmd | 0x402);
    result="PCI memory or interrupt mask refused";
    if (pci->configRead16(4)!=(cmd|0x402)) goto done;
    result="receiver busy or inaccessible";
    for (unsigned i=0;i<20;++i)
        if (oc_rd(&d,0,OC_CIO2_CDMAC0(i)) & OC_CIO2_CDMAC0_DMA_EN) goto done;
    for (unsigned i=0;i<4;++i)
        if (oc_rd(&d,0,OC_CIO2_PIPE_BASE(i)+OC_CIO2_CSIRX_ENABLE)!=0) goto done;
    if (!pads.map() || !pads.idle(Pads::rst) || !pads.idle(Pads::clk) || !pads.idle(Pads::led)) {
        result="camera GPIO not idle"; goto done;
    }
    result="private DMA buffers unavailable";
#ifdef ORCHARD_VIDEO_BURST
    if (oc_cio2_setup(ring,&d,1,2,419200000,w,h,out.burst?OC_CIO2_MAX_BUFS:6)) goto done;
#else
    if (oc_cio2_setup(ring,&d,1,2,419200000,w,h,6)) goto done;
#endif
    pins=true;
    result="sensor power sequence failed";
    if (!pads.put(Pads::led,true) || !pads.put(Pads::clk,true)) goto done;
    IOSleep(2);
    if (!pads.put(Pads::rst,true)) goto done;
    IOSleep(10);
    result="sensor ID, mode or test-pattern readback failed";
    if (!configure(n,Output::pattern)) goto done;
#ifdef ORCHARD_VIDEO_BURST
    if (crop && out.wide) {
        // 1280x960 centred window, 2:1 in both axes, same 640x480 transport.
        if (!writeReg(n,0x3800,2,672) || !writeReg(n,0x3802,2,498) ||
            !writeReg(n,0x3804,2,1952) || !writeReg(n,0x3806,2,1458) ||
            !writeReg(n,0x3808,2,w) || !writeReg(n,0x380a,2,h) ||
            !expect(n,0x3808,2,w) || !expect(n,0x380a,2,h) ||
            !expect(n,0x3814,1,0x31) || !expect(n,0x3815,1,0x31) ||
            !expect(n,0x3820,1,0x43) || !expect(n,0x3821,1,0x1f) ||
            !expect(n,0x5e00,1,Output::pattern)) goto done;
    } else
#endif
    if (crop) {
        // Unbinned centre crop with unchanged pixel clock, line and frame periods.
        if (!writeReg(n,0x3800,2,992) || !writeReg(n,0x3802,2,738) ||
            !writeReg(n,0x3804,2,1632) || !writeReg(n,0x3806,2,1218) ||
            !writeReg(n,0x3814,1,0x11) || !writeReg(n,0x3815,1,0x11) ||
            !writeReg(n,0x3820,1,0x42) || !writeReg(n,0x3821,1,0x1e) ||
            !writeReg(n,0x3808,2,w) || !writeReg(n,0x380a,2,h) ||
            !expect(n,0x3808,2,w) || !expect(n,0x380a,2,h) || !expect(n,0x5e00,1,Output::pattern)) goto done;
    }
    idleState=oc_rd(&d,0,0x1408);
    if (idleState==UINT32_MAX) { result="CIO2 power register unavailable"; goto done; }
    oc_wr(&d,0,0x1408,8); resumed=true; IOSleep(1);
    result="receiver unavailable after resume";
    if (oc_rd(&d,0,OC_CIO2_CDMAC0(0))==UINT32_MAX) goto done;
    receiver=true;
    result="receiver start failed";
    if (oc_cio2_start(ring)) goto done;
    result="sensor stream enable failed";
    if (!writeReg(n,0x0100,1,1)) goto done;
    {
#ifdef ORCHARD_VIDEO_BURST
        int r=out.burst ? oc_cio2_wait_video(ring,extra,600) : oc_cio2_wait_burst(ring,&frame,600);
#else
        int r=oc_cio2_wait_burst(ring,&frame,600);
#endif
        result=r==0 ? "no full frame in burst" : "invalid burst or receiver stopped";
        uint32_t led=0;
        complete=r==1 && expect(n,0x5e00,1,Output::pattern) && pads.output(Pads::led,led) && (led&1);
        if (r!=1) oc_cio2_dump(ring,"front-frame");
    }
done:
    if (pins) {
        if (ring->running) (void)writeReg(n,0x0100,1,0);
        const bool rst=pads.put(Pads::rst,false);
        IOSleep(1);
        const bool clk=pads.put(Pads::clk,false);
        if (!(rst && clk && pads.put(Pads::led,false))) { offline=true; result="sensor shutdown unconfirmed"; }
    }
    if (ring->running) oc_cio2_stop(ring);
    else if (d.master) { bool halted=false; oc_stop_cio2(&d,&halted); }
    if (receiver && !d.quarantine) oc_wr(&d,0,0x1500,0);
    if (complete && !offline && !d.master && !d.quarantine) {
#ifdef ORCHARD_VIDEO_BURST
        if (out.burst) result=out.collectBatch(extra,*ring,w,h);
        else
#endif
        result=out.collect(frame,*ring,w,h);
    }
    oc_cio2_release(ring);
    if (d.quarantine) { offline=true; result="DMA halt unconfirmed; mappings retained"; }
    if (resumed && !d.quarantine && (idleState & 4)) oc_wr(&d,0,0x1408,4);
    pci->configWrite16(4,cmd);
    if (pm&3) pci->configWrite16(cap+4,pm & ~0x8000u);
    if (pci->configRead16(4)!=cmd || (pci->configRead16(cap+4)&3)!=(pm&3)) {
        offline=true; result="PCI restore unconfirmed";
    }
    IOFree(ring,sizeof(*ring)); map->release(); return result;
}
}
