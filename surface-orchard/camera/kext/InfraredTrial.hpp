// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_IR_GUARD) || !defined(ORCHARD_IR_PATTERN) || ORCHARD_SCENE_WARMUP != 3
#error The offline pattern variant requires the guarded, three-frame warmup build
#endif
#include "InfraredPattern.hpp"
#include "InfraredBars.h"
#include "InfraredMappings.hpp"
#include "InfraredReceiver.h"
#ifdef ORCHARD_IR_PREVIEW
#include "InfraredPreview.hpp"
#endif
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>

namespace {
using IRResult=orchard::infrared::Pattern;
struct IRSensor : InfraredIdentitySensor {
    IOService *owner;
    IOPCIDevice *receiver;
    Nub *rear;
    uint64_t began;
    uint64_t requested=0;
#ifdef ORCHARD_MAPPED_VIDEO
    const uint64_t *generation=nullptr;
#endif
#ifdef ORCHARD_IR_PREVIEW
    OCInfraredPacket *output=nullptr;
    uint64_t sequence=0;
    bool passive() const { return output!=nullptr; }
#else
    static constexpr bool passive() { return false; }
#endif
    bool inTime() const {
        const uint64_t now=oc_now_us();
        return now>=began && now-began<2000000 && !owner->isInactive() &&
               !receiver->isInactive() && owner->getProvider()==receiver &&
               receiver->isOpen(owner) && nub->isOpen(owner) && rgb->isOpen(owner) &&
               rear->isOpen(owner);
    }
    bool rgbIdle() const {
        using orchard::rear::Pin;
        return InfraredIdentitySensor::rgbIdle() && rearMatches(rear) &&
               pads.idle(RearSensor::pad(Pin::clock)) && pads.idle(RearSensor::pad(Pin::reset)) &&
               pads.idle(RearSensor::pad(Pin::led));
    }
    bool read(uint16_t address,uint8_t &v) const {
        if (!orchard::infrared::guarded(*this)) return false;
        UInt8 reg[]={UInt8(address>>8),UInt8(address)};
        return nub->writeReadI2C(reg,2,&v,1)==kIOReturnSuccess;
    }
    bool write(uint16_t address,uint8_t value) {
        if (!orchard::infrared::guarded(*this) || address==0x3005 ||
            (address>>8)==0x3b || (address>>8)==0x3d) return false;
        if (address==0x0100 && value) {
            if (requested || value!=1) return false;
            requested=oc_now_us();
        }
        return writeReg(nub,address,1,value);
    }
};

struct IRReceiver {
    oc_dev &dev;
    oc_cio2 &ring;
    oc_cio2_frame frame{};
    uint32_t idle=0;
    bool resumed=false;
#ifdef ORCHARD_IR_PREVIEW
    OCInfraredPacket *output=nullptr;
    uint64_t sequence=0;
#endif
    bool start() {
        if (!orchard::infrared::mapped<IODMACommand,IOBufferMemoryDescriptor>(ring,kIODirectionOut) ||
            !oc_ir_table(&ring,nullptr) || !oc_ir_channels(&dev,false)) return false;
        idle=oc_rd(&dev,0,0x1408);
        if (idle==UINT32_MAX) return false;
        resumed=true;
        oc_wr(&dev,0,0x1408,8);
        IOSleep(1);
        return oc_ir_channels(&dev,false) && !oc_cio2_start(&ring);
    }
    bool ready() const {
#ifdef ORCHARD_MAPPED_VIDEO
        if (!orchard::cio2::activeCapture(dev)) return false;
#endif
        return oc_ir_receiving(&ring);
    }
    bool collect(IRSensor &sensor) {
        // Three complete warmup frames before the requested descriptor. Reject stale
        // data and late completion. No rearming or export of image memory.
        for (unsigned i=0;i<150 && orchard::infrared::guarded(sensor);++i) {
#ifdef ORCHARD_MAPPED_VIDEO
            if (!orchard::cio2::activeCapture(dev)) return false;
#endif
            const auto now=oc_now_us();
            if (!sensor.requested || now<sensor.requested || now-sensor.requested>=600000)
                return false;
            const int rc=oc_cio2_wait_burst(&ring,&frame,4);
            if (rc) return rc==1 && frame.t_us>=sensor.requested &&
                    frame.t_us-sensor.requested>=90000 && frame.t_us-sensor.requested<600000;
        }
        return false;
    }
    bool stop() {
        const bool started=ring.running;
        if (started) oc_cio2_stop(&ring);
        else if (dev.master) { bool halted=false; oc_stop_cio2(&dev,&halted); }
        if (dev.master || dev.quarantine) return false;
        if (started && !oc_ir_detach_table(&ring)) {
            dev.quarantine=true;
            return false;
        }
        if (resumed && !oc_ir_channels(&dev,false)) return false;
        if (resumed && (idle&4)) oc_wr(&dev,0,0x1408,4);
        return true;
    }
    bool valid() const {
        if (dev.master || dev.quarantine || ring.running || frame.buf>=OCIRSlots ||
            frame.buf!=frame.slot) return false;
        if (!orchard::infrared::mapped<IODMACommand,IOBufferMemoryDescriptor>(ring,kIODirectionIn)) return false;
#ifdef ORCHARD_IR_PREVIEW
        if (output) {
            if (!oc_ir_table(&ring,&frame) || oc_ir_bars(&ring,&frame)) return false;
            return orchard::infrared::stage(*output,frame.data,frame.bytes,sequence,frame.t_us);
        }
#endif
        return oc_ir_bars(&ring,&frame);
    }
};

IRResult runIRPattern(IRSensor &sensor) {
    auto pci=sensor.receiver;
    UInt8 cap=0;
    if (!pci->findPCICapability(1,&cap) || cap<0x40 || cap>0xf8) return IRResult::busy;
    const auto pm=pci->configRead16(cap+4),cmd=pci->configRead16(4);
    if (pm==0xffff || cmd==0xffff || (cmd&4) || !sensor.pads.map(true) ||
        !orchard::infrared::quiescent(sensor) || !sensor.dark()) return IRResult::busy;
    auto bar=pci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    IOMemoryMap *map=bar && bar->getLength()==65536 ? bar->map() : nullptr;
    if (!map || !map->getVirtualAddress() || map->getLength()!=65536) {
        OSSafeReleaseNULL(map);
        return IRResult::receiver;
    }
    auto ring=static_cast<oc_cio2 *>(IOMallocZero(sizeof(oc_cio2)));
    if (!ring) { map->release(); return IRResult::receiver; }
    oc_dev dev{};
    dev.pci=pci;
    dev.reg[0]=reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
    dev.regLen[0]=map->getLength();
    auto test=[&]() {
        if (pm&3) { pci->configWrite16(cap+4,pm&~0x8003u); IOSleep(10); }
        if ((pci->configRead16(cap+4)&3) || pci->configRead16(4)!=cmd) return IRResult::receiver;
        pci->configWrite16(4,cmd|0x402);
        if (pci->configRead16(4)!=(cmd|0x402)) return IRResult::receiver;
        if (!oc_ir_channels(&dev,false)) return IRResult::busy;
#ifdef ORCHARD_MAPPED_VIDEO
        if (!sensor.generation ||
            !orchard::cio2::bindCapture(dev,*ring,*sensor.owner,*sensor.generation))
            return IRResult::receiver;
#endif
        if (oc_ir_prepare(ring,&dev)) return IRResult::receiver;
        IRReceiver rx{dev,*ring};
        sensor.began=oc_now_us();
#ifdef ORCHARD_IR_PREVIEW
        rx.output=sensor.output;
        rx.sequence=sensor.sequence;
#endif
        return orchard::infrared::patternTrial(sensor,rx);
    };
    IRResult result=test();
    oc_cio2_release(ring);
#ifdef ORCHARD_MAPPED_VIDEO
    if (!orchard::cio2::releaseCapture(dev)) result=IRResult::shutdown;
#endif
    if (!dev.master && !dev.quarantine) {
        pci->configWrite16(4,cmd);
        if (pm&3) pci->configWrite16(cap+4,pm&~0x8000u);
    }
    if (dev.master || dev.quarantine || pci->configRead16(4)!=cmd ||
        (pci->configRead16(cap+4)&3)!=(pm&3)) result=IRResult::shutdown;
    IOFree(ring,sizeof(*ring));
    map->release();
    return result;
}

IOReturn testIRPattern(IOService *owner,IOPCIDevice *pci,const char *&state,bool &offline
#ifdef ORCHARD_MAPPED_VIDEO
                       ,const uint64_t &generation
#endif
#ifdef ORCHARD_IR_PREVIEW
                       ,OCInfraredPacket *preview=nullptr,uint64_t sequence=0
#endif
                       ) {
    state="IR pattern resources unavailable";
    if (!pci || pci->isInactive() || pci->getBusNumber()!=0 || pci->getDeviceNumber()!=20 ||
        pci->getFunctionNumber()!=3 || pci->configRead32(0)!=0x9d328086 ||
        pci->isOpen() || !pci->open(owner)) return kIOReturnBusy;
    OSDictionary *match=IOService::serviceMatching("VoodooI2CDeviceNub");
    OSIterator *it=match ? IOService::getMatchingServices(match) : nullptr;
    OSSafeReleaseNULL(match);
    Nub *ir=nullptr;
    if (it) {
        while (auto obj=it->getNextObject()) {
            auto nub=OSDynamicCast(VoodooI2CDeviceNub,obj);
            if (!infraredMatches(nub)) continue;
            if (ir) { OSSafeReleaseNULL(ir); break; }
            nub->retain();
            ir=nub;
        }
        if (!it->isValid()) OSSafeReleaseNULL(ir);
        it->release();
    }
    auto rgb=front();
    auto rear=copyRear();
    IRResult result=IRResult::busy;
    const bool a=ir && !ir->isOpen() && ir->open(owner);
    const bool b=a && rgb && !rgb->isOpen() && rgb->open(owner);
    const bool c=b && rear && !rear->isOpen() && rear->open(owner);
    if (c) {
        IRSensor sensor{{ir,{},rgb},owner,pci,rear,0};
#ifdef ORCHARD_MAPPED_VIDEO
        sensor.generation=&generation;
#endif
#ifdef ORCHARD_IR_PREVIEW
        sensor.output=preview;
        sensor.sequence=sequence;
#endif
        result=runIRPattern(sensor);
        rear->close(owner);
    }
    if (b) rgb->close(owner);
    if (a) ir->close(owner);
    OSSafeReleaseNULL(rear);
    OSSafeReleaseNULL(rgb);
    OSSafeReleaseNULL(ir);
    pci->close(owner);
    switch (result) {
        case IRResult::busy: return kIOReturnBusy;
        case IRResult::indicator: state="IR indicator lost"; break;
        case IRResult::power: state="IR power failed"; break;
        case IRResult::identity: state="IR ID or standby failed"; break;
        case IRResult::reference: state="IR passive reset check failed"; break;
        case IRResult::setup: state="IR fixed configuration failed"; break;
        case IRResult::readback: state="IR output or readback failed"; break;
        case IRResult::receiver: state="IR receiver failed"; break;
        case IRResult::stream: state="IR mode transition failed"; break;
        case IRResult::frame: state="IR frame incomplete"; break;
        case IRResult::invalid: state="IR pattern not verified"; break;
        case IRResult::shutdown: state="IR shutdown unconfirmed"; offline=true; break;
        case IRResult::passed:
#ifdef ORCHARD_IR_PREVIEW
            if (preview) { state="passive exposure stopped"; return kIOReturnSuccess; }
#endif
            state="OV7251 vertical bars verified"; return kIOReturnSuccess;
    }
    return kIOReturnIOError;
}
}
