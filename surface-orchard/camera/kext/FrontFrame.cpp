// One fixed test-pattern exposure. No user client, address parameters or pixel publication.
#include <IOKit/IOUserClient.h>
#include <IOKit/IOLib.h>
#include <IOKit/pci/IOPCIDevice.h>
#include "FrontPads.hpp"
#include "OrchardBarStrip.h"
#include "OrchardOV5693Table.h"
#include "VoodooSerial/VoodooSerial/VoodooI2C/VoodooI2CDevice/VoodooI2CDeviceNub.hpp"
extern "C" {
#include "oc_cio2.h"
}

namespace {
using Nub = VoodooI2CDeviceNub;
Nub *front()
{
    auto m = IOService::serviceMatching("VoodooI2CDeviceNub");
    if (!m) return nullptr;
    auto it = IOService::getMatchingServices(m);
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
bool configure(Nub *n)
{
    if (!expect(n,0x300a,2,0x5690) || !writeReg(n,0x0103,1,1)) return false;
    IOSleep(5);
    for (auto &r:global_regs) if (!writeReg(n,r.reg,1,r.val)) return false;
    static constexpr struct { uint16_t reg; uint8_t len; unsigned val; } mode[]={
        {0x3800,2,16},{0x3802,2,6},{0x3804,2,2608},{0x3806,2,1950},
        {0x3810,2,0},{0x3812,2,0},{0x3808,2,width},{0x380a,2,height},
        {0x380c,2,2688},{0x380e,2,2078},{0x3814,1,0x31},{0x3815,1,0x31},
        {0x3820,1,0x43},{0x3821,1,0x1f},{0x3500,3,0x4000},{0x350a,2,0x80},
        {0x3400,2,1024},{0x3402,2,1024},{0x3404,2,1024},{0x5e00,1,0x80}
    };
    for (auto &r:mode) if (!writeReg(n,r.reg,r.len,r.val)) return false;
    return expect(n,0x0100,1,0) && expect(n,0x3808,2,width) &&
           expect(n,0x380a,2,height) && expect(n,0x5e00,1,0x80);
}
}

class OrchardFrontFrame : public IOService {
    OSDeclareDefaultStructors(OrchardFrontFrame)
    IOLock *lock=nullptr;
    bool offline=false;
    const char *capture(IOPCIDevice *pci,Nub *n,bool crop) {
        UInt8 cap=0;
        if (!pci->findPCICapability(1,&cap) || cap<0x40 || cap>0xf8) return "missing PCI power capability";
        auto pm=pci->configRead16(cap+4), cmd=pci->configRead16(4);
        if (pm==0xffff || cmd==0xffff || (cmd & 4)) return "PCI state not idle";
        auto bar=pci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
        if (!bar || bar->getLength()!=65536) return "unexpected CIO2 BAR";
        auto map=bar->map();
        if (!map || map->getLength()!=65536) { OSSafeReleaseNULL(map); return "CIO2 mapping unavailable"; }
        oc_dev d{}; d.pci=pci;
        d.reg[0]=reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
        auto ring=static_cast<oc_cio2 *>(IOMallocZero(sizeof(oc_cio2)));
        if (!ring) { map->release(); return "no ring storage"; }
        Pads pads; bool pins=false, receiver=false, resumed=false;
        uint32_t idleState=0;
        oc_cio2_frame frame{};
        uint8_t strip[OC_BAR_COLUMNS*3]{};
        bool complete=false, sampled=false;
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
        if (oc_cio2_setup(ring,&d,1,2,419200000,w,h,6)) goto done;
        pins=true;
        result="sensor power sequence failed";
        if (!pads.put(Pads::led,true) || !pads.put(Pads::clk,true)) goto done;
        IOSleep(2);
        if (!pads.put(Pads::rst,true)) goto done;
        IOSleep(10);
        result="sensor ID, mode or test-pattern readback failed";
        if (!configure(n)) goto done;
        if (crop) {
            // Unbinned centre crop with unchanged pixel clock, line and frame periods.
            if (!writeReg(n,0x3800,2,992) || !writeReg(n,0x3802,2,738) ||
                !writeReg(n,0x3804,2,1632) || !writeReg(n,0x3806,2,1218) ||
                !writeReg(n,0x3814,1,0x11) || !writeReg(n,0x3815,1,0x11) ||
                !writeReg(n,0x3820,1,0x42) || !writeReg(n,0x3821,1,0x1e) ||
                !writeReg(n,0x3808,2,w) || !writeReg(n,0x380a,2,h) ||
                !expect(n,0x3808,2,w) || !expect(n,0x380a,2,h) || !expect(n,0x5e00,1,0x80)) goto done;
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
            int r=oc_cio2_wait_burst(ring,&frame,600);
            result=r==0 ? "no full frame in burst" : "invalid burst or receiver stopped";
            complete=r==1 && expect(n,0x5e00,1,0x80);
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
            sampled=oc_bar_strip(frame.data,frame.bytes,w,h,ring->bpl,strip);
            result=sampled ? "complete nonuniform test-mode frame" : "complete frame, uniform colour profile";
        }
        oc_cio2_release(ring);
        if (d.quarantine) { offline=true; result="DMA halt unconfirmed; mappings retained"; }
        if (resumed && !d.quarantine && (idleState & 4)) oc_wr(&d,0,0x1408,4);
        pci->configWrite16(4,cmd);
        if (pm&3) pci->configWrite16(cap+4,pm & ~0x8000u);
        if (pci->configRead16(4)!=cmd || (pci->configRead16(cap+4)&3)!=(pm&3)) {
            offline=true; result="PCI restore unconfirmed";
        }
        if (sampled && !offline) setProperty("TestBarStripRGB",strip,sizeof(strip));
        IOFree(ring,sizeof(*ring)); map->release(); return result;
    }
public:
    bool start(IOService *provider) override {
        auto p=OSDynamicCast(IOPCIDevice,provider);
        if (!p || p->getBusNumber()!=0 || p->getDeviceNumber()!=20 || p->getFunctionNumber()!=3 ||
            p->configRead32(0)!=0x9d328086 || !IOService::start(p)) return false;
        lock=IOLockAlloc(); if (!lock) return false;
        setProperty("ProbeResult","idle"); registerService(); return true;
    }
    void stop(IOService *provider) override {
        if (lock) { IOLockLock(lock); offline=true; IOLockUnlock(lock); }
        IOService::stop(provider);
    }
    void free() override { if (lock) IOLockFree(lock); IOService::free(); }
    IOReturn setProperties(OSObject *o) override {
        if (IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
            return kIOReturnNotPrivileged;
        auto dict=OSDynamicCast(OSDictionary,o);
        if (!dict || dict->getCount()!=1) return kIOReturnBadArgument;
        bool crop=dict->getObject("TestFrontCrop")==kOSBooleanTrue;
        if (!crop && dict->getObject("TestFrontFrame")!=kOSBooleanTrue) return kIOReturnBadArgument;
        IOLockLock(lock);
        removeProperty("TestBarStripRGB");
        const char *s="trial unavailable";
        auto p=OSDynamicCast(IOPCIDevice,getProvider());
        if (!offline && !isInactive() && p && !p->isInactive() && p->open(this)) {
            auto n=front(); s="front sensor not attached";
            if (n) { s=capture(p,n,crop); n->release(); }
            p->close(this);
        }
        setProperty("ProbeResult",s);
        bool ok=!strcmp(s,"complete nonuniform test-mode frame");
        IOLockUnlock(lock);
        return ok ? kIOReturnSuccess : kIOReturnNotReady;
    }
};
OSDefineMetaClassAndStructors(OrchardFrontFrame,IOService)
