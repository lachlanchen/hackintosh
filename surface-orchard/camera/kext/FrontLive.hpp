#pragma once
#include "FrontContinuous.h"
#include "FrontField.hpp"
#ifdef ORCHARD_REAR_LIVE
#include "RearVideoControl.hpp"
#ifdef ORCHARD_REAR_METER_TEST
#include "RearExposure.hpp"
#endif
#if !defined(ORCHARD_PACKED_FIELD) || !defined(ORCHARD_REAR_ID) || defined(ORCHARD_REAR_BARS)
#error Rear video is isolated from the one-shot colour-bar trial.
#endif
#endif
#ifdef ORCHARD_PACKED_FIELD
#include "FrontPacked.hpp"
#endif
#ifdef KERNEL
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#endif

namespace {
// All operations are serialized by the service lock. The buffers are never
// mapped to a user task. The session owns the camera until end() completes.
struct LiveDevice {
    oc_dev dev{};
    oc_cio2 ring{};
#ifdef ORCHARD_MAPPED_VIDEO
    const uint64_t *generation=nullptr;
#ifdef ORCHARD_STATION_VIDEO
    const orchard::fusion::StationVideo *station=nullptr;
#endif
#endif
    Pads pads;
    IOPCIDevice *pci=nullptr;
    IOMemoryMap *map=nullptr;
    Nub *sensor=nullptr;
    UInt8 cap=0;
    UInt16 pm=0,cmd=0;
    uint32_t idle=0;
    unsigned warmup=3;
    bool powered=false,pins=false,resumed=false;
#ifdef ORCHARD_REAR_LIVE
    bool rearMode=false;
    CalibrationSensor rear{};
#ifdef ORCHARD_REAR_METER_TEST
    orchard::rear::meter::Control<ORCHARD_REAR_METER_TEST> meter{};
#endif

    const char *setupRear() {
        using orchard::rear::Pin;
        rear.nub=sensor;
#ifdef ORCHARD_PHYSICAL_GPIO
        if (!rearMatches(sensor)) return "rear sensor mismatch";
        if (!rear.pads.map()) return rear.pads.failure;
        if (!rear.idle(Pin::led)) return "rear indicator not idle";
        if (!rear.idle(Pin::clock)) return "rear clock not idle";
        if (!rear.idle(Pin::reset)) return "rear reset not idle";
#else
        if (!rearMatches(sensor) || !rear.pads.map() || !rear.idle(Pin::led) ||
            !rear.idle(Pin::clock) || !rear.idle(Pin::reset)) return "rear GPIO not idle";
#endif
        if (oc_cio2_setup(&ring,&dev,0,4,360000000,OCRearVideoWidth,OCRearVideoHeight,8))
            return "rear buffer allocation failed";
        rear.deadline=oc_now_us()+2000000;
        pins=true;
        if (!rear.set(Pin::led,true) || !rear.lit() || !rear.set(Pin::clock,true))
            return "rear indicator or clock failed";
        rear.wait(2);
        if (!rear.lit() || !rear.set(Pin::reset,true)) return "rear reset failed";
        rear.wait(12);
        const char *error=orchard::rear::prepareScene(rear);
#ifdef ORCHARD_REAR_METER_TEST
        if (!error && !meter.standby(rear)) return "rear exposure setup refused";
#endif
        return error;
    }
    const char *next(OCRearPacket &out,uint64_t seq) {
#ifdef ORCHARD_MAPPED_VIDEO
        if (!orchard::cio2::activeCapture(dev)) return "rear mapper lost";
#endif
        if (!rearMode || !ring.running || !sensor || rear.nub!=sensor || sensor->isInactive())
            return "rear sensor unavailable";
        rear.deadline=oc_now_us()+(warmup ? 700000 : 220000);
        if (!rear.lit()) return "rear indicator lost";
        oc_cio2_frame frame{};
        int rc=oc_cio2_live(&ring,&frame,&warmup,warmup ? 600 : 140);
#ifdef ORCHARD_MAPPED_VIDEO
        if (!orchard::cio2::activeCapture(dev)) return "rear mapper lost";
#endif
        if (rc!=1) return ring.live_error ? ring.live_error : "rear frame timeout";
        if (!rear.lit() || ring.segmented || frame.buf>=ring.nbuf || frame.slot!=frame.buf ||
            ring.port!=0 || ring.lanes!=4 || ring.link_freq!=360000000 || !frame.data)
            return "invalid rear receiver state";
        auto &buffer=ring.buf[frame.buf];
        auto dma=static_cast<IODMACommand *>(buffer.command);
        if (!buffer.valid || buffer.va!=frame.data || buffer.bytes!=frame.bytes ||
            !dma || dma->synchronize(kIODirectionIn)!=kIOReturnSuccess) return "rear sync failed";
        if (!orchard::rear::packet(out,frame.data,ring.width,ring.height,ring.bpl,frame.bytes,seq,frame.t_us))
            return "invalid rear frame";
        if (!rear.lit()) return "rear indicator lost";
        oc_cio2_requeue(&ring,&frame);
#ifdef ORCHARD_REAR_METER_TEST
        if (!meter.observe(rear,out)) return "rear exposure update failed";
#endif
        return nullptr;
    }
#endif

    bool light() const {
        uint32_t value=0;
        return pads.output(Pads::led,value) && (value&1);
    }
    bool setWindow(orchard::Window f) {
        if (!configure(sensor,0)) return false;
        struct Setting { uint16_t reg; unsigned size,value; };
        const Setting mode[]={
            {0x3800,2,f.x},{0x3802,2,f.y},{0x3804,2,f.x+f.w},{0x3806,2,f.y+f.h},
            {0x3814,1,f.bin?0x31u:0x11u},{0x3815,1,f.bin?0x31u:0x11u},
            {0x3820,1,f.bin?0x43u:0x42u},{0x3821,1,f.bin?0x1fu:0x1eu},
            {0x3808,2,f.width()},{0x380a,2,f.height()}
        };
        for (auto &s:mode) if (!writeReg(sensor,s.reg,s.size,s.value)) return false;
        for (auto &s:mode) if (!expect(sensor,s.reg,s.size,s.value)) return false;
        return expect(sensor,0x0100,1,0) && expect(sensor,0x5e00,1,0);
    }
    const char *begin(IOService *service,IOPCIDevice *device,orchard::Field field) {
        if (pci || dev.quarantine || !device || device->isInactive() ||
            device->configRead32(0)!=0x9d328086 || !device->open(service)) return "receiver busy";
        pci=device;
#ifdef ORCHARD_REAR_LIVE
        auto n=rearMode ? copyRear() : front();
#else
        auto n=front();
#endif
        if (!n || n->isOpen() || !n->open(service)) {
            OSSafeReleaseNULL(n);
#ifdef ORCHARD_REAR_LIVE
            if (rearMode) return "rear sensor busy";
#endif
            return "front sensor busy";
        }
        sensor=n;
        if (!pci->findPCICapability(1,&cap) || cap<0x40 || cap>0xf8) return "PCI capability missing";
        pm=pci->configRead16(cap+4); cmd=pci->configRead16(4);
        if (pm==0xffff || cmd==0xffff || (cmd&4)) return "PCI not idle";
        auto bar=pci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
        if (!bar || bar->getLength()!=65536 || !(map=bar->map()) || map->getLength()!=65536)
            return "CIO2 mapping unavailable";
        dev.pci=pci;
        dev.reg[0]=reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
        powered=true;
        if (pm&3) { pci->configWrite16(cap+4,pm&~0x8003u); IOSleep(10); }
        if (pci->configRead16(cap+4)&3) return "CIO2 not in D0";
        pci->configWrite16(4,cmd|0x402);
        if (pci->configRead16(4)!=(cmd|0x402)) return "PCI command refused";
#ifdef ORCHARD_MAPPED_VIDEO
#ifdef ORCHARD_STATION_VIDEO
        if (!generation || !orchard::cio2::bindCapture(dev,ring,*service,*generation,station))
#else
        if (!generation || !orchard::cio2::bindCapture(dev,ring,*service,*generation))
#endif
            return "dedicated capture mapping unavailable";
#endif
        for (unsigned i=0;i<20;++i)
            if (oc_rd(&dev,0,OC_CIO2_CDMAC0(i))&OC_CIO2_CDMAC0_DMA_EN) return "DMA active";
        for (unsigned i=0;i<4;++i)
            if (oc_rd(&dev,0,OC_CIO2_PIPE_BASE(i)+OC_CIO2_CSIRX_ENABLE)) return "receiver unavailable";
#ifdef ORCHARD_REAR_LIVE
        if (rearMode) {
            if (const char *error=setupRear()) return error;
        } else
#endif
        {
#ifdef ORCHARD_PHYSICAL_GPIO
            if (!pads.map()) return pads.failure;
            if (!pads.idle(Pads::rst)) return "front reset not idle";
            if (!pads.idle(Pads::clk)) return "front clock not idle";
            if (!pads.idle(Pads::led)) return "front indicator not idle";
#else
            if (!pads.map() || !pads.idle(Pads::rst) || !pads.idle(Pads::clk) || !pads.idle(Pads::led))
                return "GPIO not idle";
#endif
            auto f=orchard::window(field);
            if (oc_cio2_setup(&ring,&dev,1,2,419200000,f.width(),f.height(),8)) return "buffer allocation failed";
            pins=true;
            if (!pads.put(Pads::led,true) || !pads.put(Pads::clk,true)) return "indicator or clock failed";
            IOSleep(2);
            if (!pads.put(Pads::rst,true)) return "front reset failed";
            IOSleep(10);
            if (!light() || !setWindow(f) || !light()) return "sensor window refused";
        }
        idle=oc_rd(&dev,0,0x1408);
        if (idle==UINT32_MAX) return "receiver inaccessible";
        oc_wr(&dev,0,0x1408,8); resumed=true; IOSleep(1);
        if (oc_rd(&dev,0,OC_CIO2_CDMAC0(0))==UINT32_MAX || oc_cio2_start(&ring))
            return "receiver start failed";
        warmup=3;
#ifdef ORCHARD_REAR_LIVE
        if (rearMode && (!orchard::rear::selected(rear,0x5e00,0) || !rear.lit()))
            return "rear pattern or indicator unsafe";
#endif
        return writeReg(sensor,0x0100,1,1) ? nullptr : "stream start failed";
    }
    const char *next(OCFrontPacket &packet,uint64_t seq) {
#ifdef ORCHARD_MAPPED_VIDEO
        if (!orchard::cio2::activeCapture(dev)) return "front mapper lost";
#endif
#ifdef ORCHARD_REAR_LIVE
        if (rearMode) return "wrong camera connection";
#endif
        if (!ring.running || !sensor || sensor->isInactive() || !light()) return "indicator or sensor lost";
        oc_cio2_frame frame{};
        int rc=oc_cio2_live(&ring,&frame,&warmup,warmup?600:140);
#ifdef ORCHARD_MAPPED_VIDEO
        if (!orchard::cio2::activeCapture(dev)) return "front mapper lost";
#endif
#ifdef ORCHARD_NATIVE_FIELD
        if (rc<0 && ring.live_error) return ring.live_error;
#endif
        if (rc!=1) return rc==0 ? "stream frame timeout" : "stream descriptor fault";
        if (frame.buf>=ring.nbuf || frame.data!=ring.buf[frame.buf].va || !light())
            return "invalid stream frame";
#ifdef ORCHARD_NATIVE_FIELD
        bool copied=false;
        if (ring.segmented) {
            if (ring.width!=2560 || ring.height!=1920 || frame.bytes!=OCPartBytes*OCFullParts)
                return "invalid native geometry";
            const uint8_t *parts[OCFullParts]={};
            for (unsigned i=0;i<OCFullParts;++i) {
                const auto &part=i ? ring.tail[frame.buf][i-1] : ring.buf[frame.buf];
                auto dma=static_cast<IODMACommand *>(part.command);
                if (!part.valid || !part.va || part.bytes!=OCPartBytes || !dma ||
                    dma->synchronize(kIODirectionIn)!=kIOReturnSuccess) return "native input sync failed";
                parts[i]=part.va;
            }
#ifdef ORCHARD_PACKED_FIELD
            copied=orchard::packed::reduce<4>(parts,frame.bytes,ring.bpl,packet,seq,frame.t_us);
#else
            copied=orchard::reduceFull(parts,frame.bytes,ring.bpl,packet,seq,frame.t_us);
#endif
        } else {
            auto dma=static_cast<IODMACommand *>(ring.buf[frame.buf].command);
            if (!dma || dma->synchronize(kIODirectionIn)!=kIOReturnSuccess) return "input sync failed";
#ifdef ORCHARD_PACKED_FIELD
            if (ring.width==1280) {
                const uint8_t *part[]={frame.data};
                copied=orchard::packed::reduce<2>(part,frame.bytes,ring.bpl,packet,seq,frame.t_us);
            } else copied=frontScenePacket(packet,frame.data,ring.width,ring.height,ring.bpl,frame.bytes,seq,frame.t_us);
#else
            copied=ring.width==1280 ?
                orchard::downsample(frame.data,frame.bytes,ring.bpl,packet,seq,frame.t_us) :
                frontScenePacket(packet,frame.data,ring.width,ring.height,ring.bpl,frame.bytes,seq,frame.t_us);
#endif
        }
        if (!light()) return "indicator lost";
#else
        auto dma=static_cast<IODMACommand *>(ring.buf[frame.buf].command);
        if (!dma || dma->synchronize(kIODirectionIn)!=kIOReturnSuccess) return "input sync failed";
        bool copied=ring.width==1280 ?
            orchard::downsample(frame.data,frame.bytes,ring.bpl,packet,seq,frame.t_us) :
            frontScenePacket(packet,frame.data,ring.width,ring.height,ring.bpl,frame.bytes,seq,frame.t_us);
#endif
        if (!copied || !frontHasPayload(packet)) return "empty raw payload";
        oc_cio2_requeue(&ring,&frame);
        return nullptr;
    }
    bool end(IOService *service) {
        if (!pci) return true;
        bool safe=true;
#ifdef ORCHARD_REAR_LIVE
        if (rearMode && pins) {
            using orchard::rear::Pin;
            const bool standby=!ring.running || rear.writeByte(0x0100,0);
            const bool reset=rear.set(Pin::reset,false);
            rear.wait(1);
            const bool clock=rear.set(Pin::clock,false);
            safe=reset && clock && rear.set(Pin::led,false) && standby;
        } else
#endif
        if (pins) {
            if (ring.running && !sensor->isInactive()) (void)writeReg(sensor,0x0100,1,0);
            const bool reset=pads.put(Pads::rst,false);
            IOSleep(1);
            const bool clock=pads.put(Pads::clk,false);
            safe=reset && clock && pads.put(Pads::led,false);
        }
        if (ring.running) oc_cio2_stop(&ring);
        else if (dev.master) { bool halted=false; oc_stop_cio2(&dev,&halted); }
        if (resumed && !dev.quarantine) {
            oc_wr(&dev,0,0x1500,0);
            if (idle&4) oc_wr(&dev,0,0x1408,4);
        }
        oc_cio2_release(&ring);
#ifdef ORCHARD_MAPPED_VIDEO
        if (!orchard::cio2::releaseCapture(dev)) safe=false;
        if (powered && !dev.master && !dev.quarantine) {
#else
        if (powered) {
#endif
            pci->configWrite16(4,cmd);
            if (pm&3) pci->configWrite16(cap+4,pm&~0x8000u);
            if (pci->configRead16(4)!=cmd || (pci->configRead16(cap+4)&3)!=(pm&3)) safe=false;
        }
        for (auto &m:pads.maps) OSSafeReleaseNULL(m);
#ifdef ORCHARD_REAR_LIVE
        for (auto &m:rear.pads.maps) OSSafeReleaseNULL(m);
        rear.nub=nullptr;
#endif
        OSSafeReleaseNULL(map);
        if (sensor) { sensor->close(service); OSSafeReleaseNULL(sensor); }
        pci->close(service); pci=nullptr;
        powered=pins=resumed=false;
        return safe && !dev.master && !dev.quarantine;
    }
};
}
