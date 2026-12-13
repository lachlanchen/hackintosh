#pragma once
#include "InfraredIdentity.hpp"
#ifdef ORCHARD_IR_GUARD
#include "InfraredSafety.hpp"
#endif

namespace {
bool infraredMatches(Nub *nub) {
    if (!nub || nub->isInactive() || strcmp(nub->getName(),"CAM3")) return false;
    auto id=OSDynamicCast(OSData,nub->getProperty("compatible"));
    auto number=[&](const char *key,unsigned expected) {
        auto n=OSDynamicCast(OSNumber,nub->getProperty(key));
        return n && n->unsigned64BitValue()==expected;
    };
    if (!id || !id->isEqualTo("INT347E",sizeof("INT347E")) || !number("i2cAddress",0x60) ||
        !number("addrWidth",7) || !number("sclHz",400000) || !number("_STA",15)) return false;
    IOService *p=nub->getProvider();
    while (p && !OSDynamicCast(IOPCIDevice,p)) p=p->getProvider();
    auto pci=OSDynamicCast(IOPCIDevice,p);
    return pci && !pci->isInactive() && pci->getBusNumber()==0 && pci->getDeviceNumber()==21 &&
           pci->getFunctionNumber()==3 && pci->configRead32(0)==0x9d638086;
}

struct InfraredIdentitySensor {
    using Pin=orchard::infrared::Pin;
    Nub *nub;
    Pads pads;
    // SKC2 on SPT-LP: GPIO 85 is D13, GPIO 130 is F10 (COM3 offset 10).
    static constexpr Pads::Pad pad(Pin p) {
        if (p==Pin::clock) return {1,0x528,0x34,20,0xac,13};
        return {2,0x450,0x24,8,0xa4,10};
    }
    bool idle(Pin p) const { return pads.idle(pad(p)); }
    bool set(Pin p,bool high) const { return pads.put(pad(p),high); }
    void wait(unsigned ms) const { IOSleep(ms); }
#ifdef ORCHARD_IR_GUARD
    Nub *rgb=nullptr;
    bool rgbIdle() const {
        return rgb && !rgb->isInactive() && infraredMatches(nub) &&
               pads.idle(Pads::clk) && pads.idle(Pads::rst);
    }
    bool dark() const { return pads.idle(Pads::led); }
    bool lit() const {
        uint32_t word=0;
        return pads.output(Pads::led,word) && (word&1u);
    }
    bool indicate(bool high) const { return pads.put(Pads::led,high); }
#endif
    bool read(unsigned address,UInt8 &v) const {
#ifdef ORCHARD_IR_GUARD
        if (!lit() || !rgbIdle() ||
            (address!=0x300a && address!=0x300b && address!=0x0100 && address!=0x3005))
#else
        if ((address!=0x300a && address!=0x300b && address!=0x0100) || !infraredMatches(nub))
#endif
            return false;
        UInt8 reg[]={UInt8(address>>8),UInt8(address)};
        return nub->writeReadI2C(reg,2,&v,1)==kIOReturnSuccess;
    }
};

#ifdef ORCHARD_IR_GUARD
IOReturn checkInfrared(IOService *owner,const char *&state,bool &blocked,bool pulse) {
    using orchard::infrared::Check;
#else
IOReturn probeInfrared(IOService *owner,const char *&state,bool &blocked) {
    using orchard::infrared::Result;
#endif
    state="IR I2C device not confirmed";
    OSDictionary *match=IOService::serviceMatching("VoodooI2CDeviceNub");
    if (!match) return kIOReturnNoMemory;
    OSIterator *it=IOService::getMatchingServices(match);
    match->release();
    if (!it) return kIOReturnNoDevice;
    Nub *nub=nullptr;
    while (auto obj=it->getNextObject()) {
        auto candidate=OSDynamicCast(VoodooI2CDeviceNub,obj);
        if (!infraredMatches(candidate)) continue;
        if (nub) { OSSafeReleaseNULL(nub); break; }
        candidate->retain();
        nub=candidate;
    }
    if (!it->isValid()) OSSafeReleaseNULL(nub);
    it->release();
    if (!nub) return kIOReturnNoDevice;
    if (nub->isOpen() || !nub->open(owner)) {
        nub->release();
        state="IR I2C device busy";
        return kIOReturnBusy;
    }
#ifdef ORCHARD_IR_GUARD
    Check result=Check::busy;
    // Reserve both camera nubs. Never power the RGB sensor just to
    // operate its white indicator, and never use the IR flash as a lamp.
    auto rgb=front();
    if (rgb && !rgb->isOpen() && rgb->open(owner)) {
        InfraredIdentitySensor sensor{nub,{},rgb};
        if (sensor.pads.map(true))
            result=pulse ? orchard::infrared::pulseIndicator(sensor)
                         : orchard::infrared::standbyWithIndicator(sensor);
        rgb->close(owner);
    }
    OSSafeReleaseNULL(rgb);
#else
    Result result=Result::busy;
    {
        InfraredIdentitySensor sensor{nub,{}};
        if (infraredMatches(nub) && sensor.pads.map(true))
            result=orchard::infrared::identify(sensor);
    }
#endif
    nub->close(owner);
    nub->release();
    switch (result) {
#ifdef ORCHARD_IR_GUARD
        case Check::pulse: state="white indicator GPIO cycled"; return kIOReturnSuccess;
        case Check::standby: state="OV7251 standby; SC_REG5 zero"; return kIOReturnSuccess;
        case Check::busy: state="IR or front busy"; return kIOReturnBusy;
        case Check::power: state="IR power failed"; break;
        case Check::read: state="IR I2C read failed"; break;
        case Check::unsafe: state="IR standby or pads not verified"; break;
        case Check::lamp: state="front indicator or interlock lost"; break;
        case Check::shutdown: blocked=true; state="IR shutdown unconfirmed"; break;
#else
        case Result::identified: state="OV7251 ID 0x7750 in standby"; return kIOReturnSuccess;
        case Result::busy: state="IR GPIO unavailable or not idle"; return kIOReturnBusy;
        case Result::power: state="IR power check failed"; break;
        case Result::bus: state="IR I2C read failed"; break;
        case Result::mismatch: state="unexpected IR sensor ID"; break;
        case Result::notStandby: state="IR standby not confirmed"; break;
        case Result::shutdown: blocked=true; state="IR shutdown unconfirmed"; break;
#endif
    }
    return kIOReturnIOError;
}
}
