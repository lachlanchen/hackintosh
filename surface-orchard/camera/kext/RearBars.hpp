#pragma once
#include "RearCalibration.hpp"
#include "RearPattern.h"

#if !defined(ORCHARD_NATIVE_FIELD) || !defined(ORCHARD_REAR_ID) || ORCHARD_SCENE_WARMUP != 3
#error The rear pattern trial requires the isolated combined video build
#endif

namespace {
using orchard::rear::Bars;

struct CalibrationSensor : RearSensor {
    uint64_t deadline;
    bool lit() const {
        return oc_now_us()<deadline && !nub->isInactive() && RearSensor::lit();
    }
    bool writeByte(uint16_t addr,uint8_t val) const {
        return !nub->isInactive() && writeReg(nub,addr,1,val);
    }
    bool readByte(uint16_t addr,uint8_t &val) const {
        UInt8 reg[]={UInt8(addr>>8),UInt8(addr)};
        return !nub->isInactive() && nub->writeReadI2C(reg,2,&val,1)==kIOReturnSuccess;
    }
};

struct PatternReceiver {
    oc_dev &dev;
    oc_cio2 &ring;
    oc_cio2_frame frame{};
    bool resumed=false;
    uint32_t idle=0;

    bool start() {
        idle=oc_rd(&dev,0,0x1408);
        if (idle==UINT32_MAX) return false;
        oc_wr(&dev,0,0x1408,8);
        resumed=true;
        IOSleep(1);
        if (oc_rd(&dev,0,OC_CIO2_CDMAC0(0))==UINT32_MAX) return false;
        return !oc_cio2_start(&ring);
    }
    bool collect(CalibrationSensor &sensor) {
        const auto until=oc_now_us()+600000;
        while (oc_now_us()<until && sensor.lit()) {
            int rc=oc_cio2_wait_burst(&ring,&frame,4);
            if (rc) return rc==1;
        }
        return false;
    }
    bool stop() {
        if (ring.running) oc_cio2_stop(&ring);
        else if (dev.master) {
            bool halted=false;
            oc_stop_cio2(&dev,&halted);
        }
        if (dev.master || dev.quarantine) return false;
        if (resumed) {
            oc_wr(&dev,0,0x1500,0);
            if (idle&4) oc_wr(&dev,0,0x1408,4);
        }
        return true;
    }
    bool valid() const {
        if (dev.master || dev.quarantine || ring.running || frame.buf>=OCRearSlots ||
            frame.slot!=frame.buf || frame.slot<3 || ring.frames!=1) return false;
        auto dma=static_cast<IODMACommand *>(ring.buf[frame.buf].command);
        return dma && dma->synchronize(kIODirectionIn)==kIOReturnSuccess && oc_rear_bars(&ring,&frame);
    }
};

// One new ring, never shared with the front stream. The caller owns both
// the PCI provider and the matching CAMR nub until all resources are retired.
Bars runRearCalibration(IOPCIDevice *pci,Nub *nub) {
    UInt8 cap=0;
    if (!pci->findPCICapability(1,&cap) || cap<0x40 || cap>0xf8) return Bars::busy;
    const auto pm=pci->configRead16(cap+4), cmd=pci->configRead16(4);
    if (pm==0xffff || cmd==0xffff || (cmd&4)) return Bars::busy;
    const auto bar=pci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    IOMemoryMap *map=bar && bar->getLength()==65536 ? bar->map() : nullptr;
    if (!map || map->getLength()!=65536) { OSSafeReleaseNULL(map); return Bars::receiver; }
    auto ring=static_cast<oc_cio2 *>(IOMallocZero(sizeof(oc_cio2)));
    if (!ring) { map->release(); return Bars::receiver; }
    oc_dev dev{};
    dev.pci=pci;
    dev.reg[0]=reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
    auto capture=[&]() -> Bars {
        if (pm&3) { pci->configWrite16(cap+4,pm&~0x8003u); IOSleep(10); }
        if (pci->configRead16(cap+4)&3) return Bars::receiver;
        pci->configWrite16(4,cmd|0x402);
        if (pci->configRead16(4)!=(cmd|0x402)) return Bars::receiver;
        for (unsigned i=0;i<20;++i)
            if (oc_rd(&dev,0,OC_CIO2_CDMAC0(i))&OC_CIO2_CDMAC0_DMA_EN) return Bars::busy;
        for (unsigned i=0;i<4;++i)
            if (oc_rd(&dev,0,OC_CIO2_PIPE_BASE(i)+OC_CIO2_CSIRX_ENABLE)) return Bars::busy;
        CalibrationSensor sensor{{nub,{}},0};
        if (!rearMatches(nub) || !sensor.pads.map() || !sensor.pads.idle(Pads::led) ||
            !sensor.pads.idle(Pads::rst) || !sensor.pads.idle(Pads::clk)) return Bars::busy;
        if (oc_rear_prepare(ring,&dev)) return Bars::receiver;
        PatternReceiver rx{dev,*ring};
        sensor.deadline=oc_now_us()+2000000;
        return orchard::rear::checkBars(sensor,rx);
    };
    Bars r=capture();
    oc_cio2_release(ring);
    pci->configWrite16(4,cmd);
    if (pm&3) pci->configWrite16(cap+4,pm&~0x8000u);
    if (pci->configRead16(4)!=cmd || (pci->configRead16(cap+4)&3)!=(pm&3) ||
        dev.master || dev.quarantine) r=Bars::shutdown;
    IOFree(ring,sizeof(*ring));
    map->release();
    return r;
}

IOReturn testRearBars(IOService *owner,IOPCIDevice *pci,const char *&state,bool &offline) {
    if (!pci || pci->isInactive() || pci->configRead32(0)!=0x9d328086 ||
        !pci->open(owner)) { state="receiver busy"; return kIOReturnBusy; }
    auto nub=copyRear();
    Bars r=Bars::busy;
    if (nub && !nub->isOpen() && nub->open(owner)) {
        r=runRearCalibration(pci,nub);
        nub->close(owner);
    }
    OSSafeReleaseNULL(nub);
    pci->close(owner);
    switch (r) {
        case Bars::passed: state="OV8865 bars verified"; return kIOReturnSuccess;
        case Bars::busy: state="rear resources not idle"; return kIOReturnBusy;
        case Bars::indicator: state="rear indicator or deadline"; break;
        case Bars::power: state="rear power failed"; break;
        case Bars::identity: state="rear ID not confirmed"; break;
        case Bars::setup: state="rear standby or setup failed"; break;
        case Bars::verify: state="rear pattern readback failed"; break;
        case Bars::receiver: state="rear receiver refused"; break;
        case Bars::stream: state="rear stream command failed"; break;
        case Bars::frame: state="rear frame incomplete"; break;
        case Bars::invalid: state="rear bars not verified"; break;
        case Bars::shutdown: offline=true; state="rear shutdown unconfirmed"; break;
    }
    return kIOReturnIOError;
}
}
