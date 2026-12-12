#pragma once
#include "RearIdentity.hpp"
#include <libkern/c++/OSNumber.h>

namespace {
bool rearMatches(Nub *nub) {
    if (!nub || nub->isInactive() || strcmp(nub->getName(),"CAMR")) return false;
    auto id=OSDynamicCast(OSData,nub->getProperty("compatible"));
    auto number=[&](const char *key,unsigned expected) {
        auto n=OSDynamicCast(OSNumber,nub->getProperty(key));
        return n && n->unsigned64BitValue()==expected;
    };
    if (!id || !id->isEqualTo("INT347A",sizeof("INT347A")) || !number("i2cAddress",0x10) ||
        !number("addrWidth",7) || !number("sclHz",400000) || !number("_STA",15)) return false;
    IOService *p=nub->getProvider();
    while (p && !OSDynamicCast(IOPCIDevice,p)) p=p->getProvider();
    auto pci=OSDynamicCast(IOPCIDevice,p);
    return pci && !pci->isInactive() && pci->getBusNumber()==0 && pci->getDeviceNumber()==21 &&
           pci->getFunctionNumber()==3 && pci->configRead32(0)==0x9d638086;
}

Nub *copyRear() {
    OSDictionary *m=IOService::serviceMatching("VoodooI2CDeviceNub");
    if (!m) return nullptr;
    OSIterator *it=IOService::getMatchingServices(m);
    m->release();
    if (!it) return nullptr;
    Nub *result=nullptr;
    while (auto obj=it->getNextObject()) {
        auto n=OSDynamicCast(VoodooI2CDeviceNub,obj);
        if (!rearMatches(n)) continue;
        if (result) { OSSafeReleaseNULL(result); break; }
        n->retain(); result=n;
    }
    if (!it->isValid()) OSSafeReleaseNULL(result);
    it->release();
    return result;
}

struct RearSensor {
    using Pin=orchard::rear::Pin;
    Nub *nub;
    Pads pads;
    // SKC0, Sunrise Point LP: GPP_A17 (LED), GPP_D11 (clock), GPP_D6 (reset).
    static constexpr Pads::Pad pad(Pin pin) {
        if (pin==Pin::led) return {0,0x488,0x28,4,0xa4,17};
        if (pin==Pin::clock) return {1,0x518,0x34,12,0xac,11};
        return {1,0x4f0,0x30,24,0xac,6};
    }
    bool idle(Pin p) const { return pads.idle(pad(p)); }
    bool set(Pin p,bool on) const { return pads.put(pad(p),on); }
    bool lit() const {
        uint32_t w=0;
        return pads.output(pad(Pin::led),w) && (w&1);
    }
    void wait(unsigned ms) const { IOSleep(ms); }
    bool readID(UInt8 (&id)[3]) const {
        if (!rearMatches(nub)) return false;
        for (unsigned i=0;i<3;++i) {
            UInt8 reg[]={0x30,UInt8(0x0a+i)};
            if (nub->writeReadI2C(reg,2,id+i,1)!=kIOReturnSuccess) return false;
        }
        return true;
    }
};

#if defined(ORCHARD_REAR_BARS) || defined(ORCHARD_REAR_LIVE)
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
#endif

#ifndef ORCHARD_REAR_LIVE
IOReturn probeRear(IOService *owner,const char *&state,bool &blocked) {
    using orchard::rear::Result;
    auto nub=copyRear();
    if (!nub) { state="rear I2C device not confirmed"; return kIOReturnNoDevice; }
    if (nub->isOpen() || !nub->open(owner)) {
        state="rear I2C device busy"; nub->release(); return kIOReturnBusy;
    }
    Result result=Result::busy;
    {
        RearSensor dev{nub,{}};
        if (rearMatches(nub) && dev.pads.map()) result=orchard::rear::identify(dev);
    }
    nub->close(owner); nub->release();
    switch (result) {
        case Result::identified: state="OV8865 ID 0x008865"; return kIOReturnSuccess;
        case Result::busy: state="rear GPIO unavailable or not idle"; return kIOReturnBusy;
        case Result::power: state="rear power or indicator check failed"; break;
        case Result::bus: state="rear I2C read failed"; break;
        case Result::mismatch: state="unexpected rear sensor ID"; break;
        case Result::shutdown: blocked=true; state="rear shutdown unconfirmed"; break;
    }
    return kIOReturnIOError;
}
#endif
}
