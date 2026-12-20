// SPDX-License-Identifier: MIT
#pragma once
#ifdef KERNEL
#error "Host only"
#endif
#include <cassert>
#include <cstdint>
#include <cstring>

using UInt8=uint8_t;
using UInt16=uint16_t;
using UInt32=uint32_t;
using UInt64=uint64_t;
enum { kIOPCIConfigVendorID=0, kIOPCIConfigCommand=4, kIOPCIConfigRevisionID=8,
       kIOPCIConfigSubSystemVendorID=44, kIOPCIPowerManagementCapability=1,
       kernel_task=1, kIODirectionOut=2, kIOReturnSuccess=0, kIODMACommandOutputHost64=10 };
static constexpr bool kOSBooleanTrue=true;
struct alignas(8) OSObject {
    unsigned refs=0;
    void release() { assert(refs); --refs; }
    virtual ~OSObject() { assert(!refs); }
};
#define OSDynamicCast(t,x) dynamic_cast<t *>(x)
#define OSSafeReleaseNULL(x) do { if (x) (x)->release(); (x)=nullptr; } while (0)

class IOService : public OSObject {
public:
    IOService *provider=nullptr;
    bool active=true, requested=true;
    uint64_t number=1;
    bool isInactive() const { return !active; }
    IOService *getProvider() { return provider; }
    bool getProperty(const char *key) {
        assert(!std::strcmp(key,"IOPCIUseDeviceMapper"));
        return requested;
    }
    uint64_t getRegistryEntryID() { return number; }
};
class IOMapper : public IOService {
public:
    inline static IOMapper *gSystem=nullptr;
    bool dedicated=true;
    unsigned page=4096;
    unsigned getPageSize() { return page; }
    bool metaCast(const char *name) {
        assert(!std::strcmp(name,"AppleVTDDeviceMapper"));
        return dedicated;
    }
};
class IOPCIDevice : public IOService {
public:
    IOService *client=nullptr;
    OSObject *parent=nullptr;
    IOService *nextClient=nullptr;
    OSObject *selected=nullptr;
    uint64_t epoch=1;
    unsigned copies=0,change=0,lose=0,bus=1,slot=0,fn=0,replace=0;
    unsigned opens=0,closes=0,onOpen=0,onClose=0;
    uint32_t vendor=0x2b3811ab,subsystem=0x045e0007,revision=0x02000000;
    UInt8 capability=0x40;
    bool pm=true;
    UInt16 command=0,power=0;
    unsigned enable=0,disable=0;
    unsigned memoryWrites=0;
    void setMemoryEnable(bool on) {
        assert(isOpen() && !(command&4));
        ++memoryWrites;
        command=on ? command|2u : command&~2u;
    }
    bool stuck=false;
    void setBusMasterEnable(bool on) {
        assert(isOpen());
        ++(on ? enable : disable);
        if (!stuck) command=on ? command|4u : command&~4u;
    }
    bool isOpen(IOService *c=nullptr) { return c ? client==c : client!=nullptr; }
    bool getProperty(const char *key) {
        return !std::strcmp(key,"iommu-parent") ? parent!=nullptr : IOService::getProperty(key);
    }
    bool open(IOService *c) {
        assert(c && c->provider==this && !client && !parent && !opens++);
        if (onOpen==1) return false;
        client=c;
        parent=selected;
        if (onOpen==2) ++epoch;
        if (onOpen==3) command^=2;
        if (onOpen==4) client=nextClient;
        if (onOpen==5) ++number;
        if (onOpen==6) power=3;
        if (onOpen==7) active=false;
        return true;
    }
    void close(IOService *c) {
        assert(client==c && c && opens==1 && !closes++);
        client=nullptr;
        if (onClose==1) ++epoch;
        if (onClose==2) command^=2;
        if (onClose==3) client=nextClient;
        if (onClose==4) active=false;
        if (onClose==5) ++number;
    }
    unsigned getBusNumber() { return bus; }
    unsigned getDeviceNumber() { return slot; }
    unsigned getFunctionNumber() { return fn; }
    bool findPCICapability(unsigned id,UInt8 *out) {
        assert(id==1 && out);
        *out=capability;
        return pm;
    }
    UInt8 configRead8(unsigned reg) { assert(reg==0x40); return 1; }
    UInt16 configRead16(unsigned reg) {
        assert(reg==4 || reg==0x44);
        return reg==4 ? command : power;
    }
    uint32_t configRead32(unsigned reg) {
        assert(!reg || reg==44 || reg==8);
        return !reg ? vendor : reg==44 ? subsystem : revision;
    }
    OSObject *copyProperty(const char *key) {
        assert(!std::strcmp(key,"iommu-parent"));
        if (++copies==change) ++epoch;
        if (copies==replace) client=nextClient;
        if (!parent || copies==lose) return nullptr;
        ++parent->refs;
        return parent;
    }
};

#ifndef ORCHARD_CAMERA_MAPS
namespace simulated {
constexpr unsigned expectedBytes=2560;
struct State {
    IOMapper *expected=nullptr;
    unsigned fault=0,allocations=0,mappings=0,syncs=0,ranges=0,completions=0,clears=0;
    bool prepared=false;
    bool retained=false;
    unsigned commandBytes=0;
    IOPCIDevice *loseDuringCreation=nullptr;
};
inline State io;
}
class IOBufferMemoryDescriptor {
    alignas(4096) uint8_t data[simulated::expectedBytes]{};
public:
    static IOBufferMemoryDescriptor *inTaskWithOptions(unsigned task,unsigned direction,
                                                        unsigned bytes,unsigned alignment) {
        using namespace simulated;
        assert(task==kernel_task && direction==kIODirectionOut && bytes==sizeof(data) &&
               alignment==4096 && !io.allocations);
        if (io.fault==1) return nullptr;
        ++io.allocations;
        return new IOBufferMemoryDescriptor;
    }
    unsigned getLength() { return sizeof(data)-(simulated::io.fault==2); }
    uint8_t *getBytesNoCopy() { return simulated::io.fault==3 ? nullptr : data; }
    void release() {
        assert(simulated::io.allocations==1 && !simulated::io.mappings);
        --simulated::io.allocations;
        delete this;
    }
};
class IODMACommand {
    IOBufferMemoryDescriptor *buffer=nullptr;
public:
    enum { kMapped=3 };
    struct Segment64 { uint64_t fIOVMAddr, fLength; };
    static IODMACommand *withSpecification(unsigned host,unsigned bits,unsigned segment,unsigned mode,
                                          unsigned transfer,unsigned alignment,IOMapper *mapper) {
        using namespace simulated;
        assert(host==kIODMACommandOutputHost64 && bits==32 && mode==kMapped &&
               alignment==256 && mapper==io.expected && mapper!=IOMapper::gSystem && !io.mappings);
        if (io.commandBytes) {
            assert(!io.allocations && mapper->refs==1 && segment==io.commandBytes &&
                   transfer==(segment+4095)/4096*4096);
            if (io.loseDuringCreation) io.loseDuringCreation->parent=nullptr;
        } else {
            assert(segment==expectedBytes && transfer==4096 && io.allocations==1 &&
                   mapper->refs==(io.retained ? 2u : 1u));
        }
        if (io.fault==4) return nullptr;
        ++io.mappings;
        return new IODMACommand;
    }
    int setMemoryDescriptor(IOBufferMemoryDescriptor *md,bool prepare) {
        using namespace simulated;
        assert(!buffer && !io.prepared && md && prepare);
        if (io.fault==5) return -1;
        buffer=md;
        io.prepared=true;
        return 0;
    }
    const IOBufferMemoryDescriptor *getMemoryDescriptor() const {
        return simulated::io.fault==6 && simulated::io.prepared ? nullptr : buffer;
    }
    int gen64IOVMSegments(UInt64 *pos,Segment64 *out,UInt32 *count) {
        using namespace simulated;
        assert(io.prepared && buffer && !*pos && *count==1 && io.ranges==io.syncs);
        ++io.ranges;
        const auto length=expectedBytes;
        *pos=length;
        *out={(1ULL<<32)-length,length};
        if (io.fault==7) return -1;
        if (io.fault==8) *count=2;
        if (io.fault==9) out->fIOVMAddr+=256;
        if (io.fault==10) --out->fLength;
        if (io.fault==11) --*pos;
        if (io.fault==12 && io.syncs==10) out->fIOVMAddr-=256;
        return 0;
    }
    int synchronize(unsigned direction) {
        using namespace simulated;
        assert(io.prepared && io.ranges==io.syncs+1 && io.syncs<10 && direction==kIODirectionOut);
        const auto *data=buffer->getBytesNoCopy();
        for (unsigned i=0;i<expectedBytes;++i)
            assert(data[i]==(i<(10-io.syncs)*256 ? uint8_t(i*17u^(10-io.syncs)) : 0));
        ++io.syncs;
        return io.fault==13 ? -1 : 0;
    }
    int complete() {
        using namespace simulated;
        assert(io.prepared && !io.completions++);
        io.prepared=false;
        return io.fault==14 ? -1 : 0;
    }
    int clearMemoryDescriptor(bool autoComplete) {
        using namespace simulated;
        assert(!autoComplete && !io.prepared && io.completions && !io.clears++);
        buffer=nullptr;
        return io.fault==15 ? -1 : 0;
    }
    void release() {
        assert(!buffer && !simulated::io.prepared && simulated::io.mappings==1);
        --simulated::io.mappings;
        delete this;
    }
};
#endif
