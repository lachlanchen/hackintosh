// SPDX-License-Identifier: MIT
#pragma once
#ifdef KERNEL
#error "Host memory only"
#endif
#include <cassert>
#include <cstdint>
#include <cstring>
#if defined(ORCHARD_BOARD_WINDOW) || defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_PORT)
namespace board_clock {
inline uint64_t step=1;
inline unsigned calls=0,back=0;
#if defined(ORCHARD_POWER_VISIT) || defined(ORCHARD_PMU_SETTLE)
inline void (*sleep)(unsigned)=nullptr;
#endif
#ifdef ORCHARD_PMU_SETTLE
inline uint64_t waited=0;
#endif
#ifdef ORCHARD_POWER_VISIT
inline unsigned regressAt=0;
#endif
#ifdef ORCHARD_ROM_PASSES
inline unsigned jumpAt=0;
#endif
#ifdef ORCHARD_PMU_PORT
inline uint64_t origin=0;
#endif
#ifdef ORCHARD_COPY_CARD
inline uint64_t (*mappedTime)(uint64_t)=nullptr;
#endif
}
#if defined(ORCHARD_POWER_VISIT) || defined(ORCHARD_PMU_SETTLE)
inline void IOSleep(unsigned ms) {
    assert(board_clock::sleep && ms==1);
    board_clock::sleep(ms);
}
#endif
inline void clock_get_uptime(uint64_t *result) {
    using namespace board_clock;
    ++calls;
    *result=(calls==back) ? 0 : calls*step;
#ifdef ORCHARD_PMU_SETTLE
    if (*result) *result+=waited;
#endif
#ifdef ORCHARD_POWER_VISIT
    if (calls==regressAt && calls>2) *result-=2*step;
#endif
#ifdef ORCHARD_ROM_PASSES
    if (jumpAt && calls>=jumpAt) *result+=2000000000ULL;
#endif
#ifdef ORCHARD_PMU_PORT
    if (*result) *result+=origin;
#endif
#ifdef ORCHARD_COPY_CARD
    if (mappedTime) *result=mappedTime(*result);
#endif
}
inline void absolutetime_to_nanoseconds(uint64_t input,uint64_t *output) { *output=input; }
#ifdef ORCHARD_COPY_CARD
inline unsigned delays=0;
#ifdef ORCHARD_COLD_COPY
void IODelay(unsigned);
#else
inline void IODelay(unsigned us) { assert(us==5); ++delays; }
#endif
#endif
#endif

using UInt8=uint8_t;
using UInt16=uint16_t;
using IOOptionBits=unsigned;
using IOByteCount=uint64_t;
constexpr unsigned kIOMemoryMapperNone=0x100000;
enum { kIOPCIConfigVendorID=0, kIOPCIConfigCommand=4, kIOPCIConfigRevisionID=8,
       kIOPCIConfigBaseAddress0=16, kIOPCIConfigSubSystemVendorID=44,
       kIOPCIPowerManagementCapability=1, kernel_task=5, kIOReturnSuccess=0,
       kIOMapAnywhere=1, kIOMapUnique=2, kIOMapReadOnly=4, kIOMapCacheMask=24, kIOMapInhibitCache=8 };
#define OSDynamicCast(t,x) static_cast<t *>(x)
#define OSSafeReleaseNULL(x) do { if (x) (x)->release(); (x)=nullptr; } while (0)

#if defined(ORCHARD_PMU_POLL) || defined(ORCHARD_PMU_HOST) || defined(ORCHARD_POWER_VISIT)
struct IOWorkLoop {
    bool own=false,on=false;
    bool inGate() const { return own; }
    bool onThread() const { return on; }
};
#endif
#ifdef ORCHARD_POWER_VISIT
using IOReturn=int;
#endif
#if defined(ORCHARD_COLD_WATCH) || defined(ORCHARD_COLD_SERVICE) || defined(ORCHARD_POWER_VISIT)
using IOPMPowerFlags=unsigned long;
constexpr IOPMPowerFlags kIOPMPowerOn=2,kIOPMInitialDeviceState=256,kIOPMDeviceUsable=0x8000;
constexpr unsigned kIOPCIDeviceOnState=2;
#endif
class IOService {
public:
#if defined(ORCHARD_COLD_SERVICE) || defined(ORCHARD_POWER_VISIT)
    unsigned terminations=0,stops=0;
    virtual int powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *) { return -1; }
    virtual int powerStateDidChangeTo(IOPMPowerFlags,unsigned long,IOService *) { return -1; }
    virtual bool willTerminate(IOService *,IOOptionBits) { ++terminations; return true; }
    virtual void stop(IOService *) { ++stops; }
#endif
#if defined(ORCHARD_PMU_POLL) || defined(ORCHARD_POWER_VISIT)
    IOWorkLoop *loop=nullptr;
    IOWorkLoop *getWorkLoop() const { return loop; }
#endif
    IOService *provider=nullptr;
    uint64_t entry=0;
    unsigned refs=0;
    uint64_t getRegistryEntryID() { return entry; }
    void retain() { ++refs; }
    void release() { assert(refs); --refs; }
    bool active=true;
    bool isInactive() const { return !active; }
    IOService *getProvider() { return provider; }
};
#if defined(ORCHARD_COLD_SERVICE) || defined(ORCHARD_POWER_VISIT)
struct IOLock;
struct IOSimpleLock;
void IOLockLock(IOLock *);
void IOLockUnlock(IOLock *);
void IOSimpleLockLock(IOSimpleLock *);
void IOSimpleLockUnlock(IOSimpleLock *);
constexpr int kIOPMAckImplied=0;
#endif
class IOMapper : public IOService {
public:
    static inline IOMapper *gSystem;
    unsigned page=4096;
    bool dedicated=true;
    unsigned getPageSize() { return page; }
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_ACR_DMA) || defined(ORCHARD_QUEUE_WINDOW)
    uint64_t mapToPhysicalAddress(uint64_t address);
#endif
    bool metaCast(const char *key) { assert(!strcmp(key,"AppleVTDDeviceMapper")); return dedicated; }
};

using OSObject=IOMapper;

struct IOMemoryMap {
    alignas(4096) uint32_t words[1024]{};
#ifdef ORCHARD_CARD_WINDOW
    void (*tick)()=nullptr;
    unsigned duplicate=0;
#endif
    unsigned task=kernel_task,options=kIOMapReadOnly|kIOMapInhibitCache,physical=0;
    uint64_t shift=0,extent=4096,bytes=4096;
    bool acquired=false,unmapped=false,released=false,fail=false;
    uintptr_t alias=0;
    unsigned getAddressTask() { return task; }
    unsigned getMapOptions() { return options; }
    uint64_t getLength() { return bytes; }
    uint64_t getPhysicalSegment(uint64_t off,IOByteCount *length,unsigned opts) {
        assert(acquired && !unmapped && !released && !off && length && opts==kIOMemoryMapperNone);
#ifdef ORCHARD_CARD_WINDOW
        if (tick) tick();
#endif
        *length=extent;
        return physical+shift;
    }
    uintptr_t getVirtualAddress() { return alias ? alias : reinterpret_cast<uintptr_t>(words); }
    int unmap() { assert(acquired && !unmapped); unmapped=true; return fail; }
    void release() {
#ifdef ORCHARD_CARD_WINDOW
        if (duplicate) { --duplicate; return; }
#endif
        assert(unmapped && !released);
        released=true;
    }
};
class IODeviceMemory {
public:
#ifdef ORCHARD_COPY_CARD
    unsigned refs=0;
    void retain() { ++refs; }
    void release() { assert(refs); --refs; }
#endif
    unsigned base=0xe0000000,length=0x1000000,calls=0,fail=0;
    uint64_t shift=0,extent=0x1000000;
    bool topology=false,routing=false,inventory=false;
#ifdef ORCHARD_PMU_PORT
    const uint8_t *rom=nullptr;
    unsigned failedDrop=0,changed=0;
#endif
#ifdef ORCHARD_BOARD_WINDOW
    const uint8_t *rom=nullptr;
    unsigned change=0,failedDrop=0;
#ifdef ORCHARD_BOARD_AUDIT
    unsigned changedWord=1023;
#endif
#ifdef ORCHARD_PMU_WINDOW
    unsigned pmu[5]={0,0,0,0,20u|(9u<<9)};
    unsigned changeGuard=0;
    const uint8_t *scratch=nullptr;
#endif
#endif
#ifdef ORCHARD_COPY_CARD
    struct Target { unsigned offset,mode; };
    Target target[10]{};
    unsigned expected=0;
    bool surveying=false;
    void *slotContext=nullptr;
    void (*slotEvent)(void *,IODeviceMemory &,IOMemoryMap &)=nullptr;
    IOMemoryMap pages[10];
#elif defined(ORCHARD_CARD_WINDOW)
    IOMemoryMap pages[32];
    unsigned repeat=0;
    struct Expected { unsigned off, bytes, mode; };
    Expected expected[32]{};
#elif defined(ORCHARD_PMU_ROUTES)
    IOMemoryMap pages[10];
#elif defined(ORCHARD_PMU_POST)
    IOMemoryMap pages[7];
#else
    IOMemoryMap pages[6];
#endif
#ifdef ORCHARD_PMU_POST
    void *postOwner=nullptr;
    void (*postEvent)(void *,unsigned)=nullptr;
#endif
    unsigned getLength() { return length; }
    uint64_t getPhysicalSegment(uint64_t off,IOByteCount *size,unsigned opts) {
        assert(!off && size && opts==kIOMemoryMapperNone);
        *size=extent;
        return base+shift;
    }
    IOMemoryMap *createMappingInTask(unsigned task,unsigned addr,unsigned mode,unsigned off,unsigned bytes) {
#ifdef ORCHARD_CARD_WINDOW
        assert(task==kernel_task && !addr && calls<32);
        const auto &want=expected[calls];
        assert(want.off==off && want.bytes==bytes &&
               mode==(kIOMapAnywhere|kIOMapUnique|want.mode));
        auto &mapped=pages[calls++];
        if (fail==calls) return nullptr;
        if (repeat==calls) {
            assert(calls>1);
            ++pages[0].duplicate;
            return &pages[0];
        }
        assert(!mapped.acquired && mapped.alias);
        mapped.acquired=true;
        mapped.physical=base+off;
        return &mapped;
#endif
        constexpr unsigned offsets[]={0,0x409000,0x502000,0x500000,0x50a000,0x508000};
        assert(task==kernel_task && !addr && bytes==4096);
        constexpr unsigned routes[]={0,0x22000,0x2000};
        constexpr unsigned survey[]={0,0x22000,0x100000};
#ifdef ORCHARD_PMU_PORT
        if (rom) {
            const auto index=calls++;
#ifdef ORCHARD_PMU_POST
            if (index>=148) {
                const auto i=index-148;
#ifdef ORCHARD_PMU_ROUTES
                assert(i<6 && off==(i<3 ? survey[i] : routes[i-3]) && postEvent && postOwner);
                const unsigned first=i<3 ? 4 : 7;
#else
                assert(i<3 && off==survey[i] && postEvent && postOwner);
                constexpr unsigned first=4;
#endif
                assert(mode==(kIOMapAnywhere|kIOMapUnique|kIOMapReadOnly|kIOMapInhibitCache));
                for (unsigned j=0;j<first;++j) assert(pages[j].unmapped && pages[j].released);
                for (unsigned j=first;j<4+i;++j) assert(pages[j].acquired && !pages[j].unmapped);
                postEvent(postOwner,i);
                if (fail==calls) return nullptr;
                auto &p=pages[4+i];
                assert(!p.acquired);
                p.acquired=true;
                p.physical=base+off;
                p.fail=failedDrop==calls;
                if (changed==calls) p.options^=kIOMapReadOnly;
                return &p;
            }
#endif
            const unsigned slot=index<3 ? index : 3;
            const bool firmware=index>=3 && index<147;
            constexpr unsigned offsets[]={0,0x22000,0x88000,0x10a000};
            assert(index<148 && off==(firmware ? 0x300000+(index-3)*4096 : offsets[slot]));
            const unsigned access=kIOMapInhibitCache|((!index || index==147) ? 0 : kIOMapReadOnly);
            assert(mode==(kIOMapAnywhere|kIOMapUnique|access));
            auto &m=pages[slot];
            if (index>3) {
                assert(m.unmapped && m.released);
                m={};
            }
            if (fail==calls) return nullptr;
            m.options=access^(changed==calls ? kIOMapReadOnly : 0);
            m.acquired=true;
            m.physical=base+off;
            m.fail=failedDrop==calls;
            if (firmware) std::memcpy(m.words,rom+(index-3)*4096,4096);
            return &m;
        }
#endif
#ifdef ORCHARD_COPY_CARD
        if (surveying) {
            constexpr unsigned seq[]={0,0x22000,0x100000,0,0x22000,0x2000};
            assert(!expected);
            assert(mode==(kIOMapAnywhere|kIOMapUnique|kIOMapReadOnly|kIOMapInhibitCache));
            if (calls>=3)
                for (unsigned i=0;i<3;++i) assert(pages[i].unmapped && pages[i].released);
            const auto n=calls++;
            if (n<6) assert(off==seq[n]);
            else {
                const auto aperture=(pages[5].words[2]+511)/512;
                assert(aperture && aperture<=8 && n-6<2*aperture);
                assert(off==0x800000+((n-6)%aperture)*4096);
                for (unsigned i=3;i<6;++i) assert(pages[i].acquired && !pages[i].unmapped);
                if (n>6) assert(pages[6].unmapped && pages[6].released);
            }
            if (calls==fail) return nullptr;
            auto &p=pages[n<6 ? n : 6];
            if (n>=6) {
                p={};
                if (slotEvent) slotEvent(slotContext,*this,p);
            }
            assert(!p.acquired);
            p.physical=base+off;
            p.acquired=true;
            return &p;
        }
        if (expected) {
            assert(calls<expected && expected<=10);
            assert(off==target[calls].offset && mode==target[calls].mode);
            auto &p=pages[calls++];
            assert(!p.acquired);
            if (calls==fail) return nullptr;
            p.acquired=true;
            p.physical=base+off;
            return &p;
        }
#endif
#ifdef ORCHARD_BOARD_WINDOW
#ifdef ORCHARD_PMU_STATUS
        if (!inventory) {
            constexpr unsigned permitted[]={0,0x22000,0x88000,0x10a000};
            assert(calls<4 && off==permitted[calls] && !rom && !scratch);
            assert(mode==(kIOMapAnywhere|kIOMapUnique|kIOMapReadOnly|kIOMapInhibitCache));
            auto &page=pages[calls++];
            if (calls==fail) return nullptr;
            assert(!page.acquired);
            page.physical=base+off;
            page.acquired=true;
            page.fail=calls==failedDrop;
            return &page;
        }
#endif
        if (rom) {
            assert(mode==(kIOMapAnywhere|kIOMapUnique|kIOMapReadOnly|kIOMapInhibitCache));
            constexpr unsigned guards[]={0,0x22000,0x88000};
            const auto index=calls++;
#ifdef ORCHARD_PMU_WINDOW
            if (index>=291) {
                const unsigned n=index-291;
                assert(n<4 && off==(n==3 ? 0x10a000u : guards[n]));
                if (!n) {
                    for (unsigned j=0;j<4;++j) assert(pages[j].unmapped && pages[j].released);
                    assert(scratch);
                    for (unsigned j=0;j<0x90000;++j) assert(!scratch[j]);
                    if (changeGuard==1) pages[0].words[0]^=1;
                    if (changeGuard==2) pages[1].words[0x40c/4]^=1;
                    if (changeGuard==3) pages[2].words[0x50/4]^=1;
                }
                for (unsigned j=0;j<n;++j) assert(pages[j].acquired && !pages[j].unmapped);
                if (calls==fail) return nullptr;
                auto &p=pages[n];
                assert(p.acquired && p.unmapped && p.released);
                p.unmapped=p.released=false;
                p.physical=base+off;
                p.fail=calls==failedDrop;
                if (n==3) {
                    std::memset(p.words,0xff,sizeof p.words);
                    constexpr unsigned fields[]={0x3c0,0x10c,0x4c,0x100,0x108};
                    for (unsigned j=0;j<5;++j) p.words[fields[j]/4]=pmu[j];
                }
                return &p;
            }
#endif
            if (index<3) assert(off==guards[index]);
            else assert(index<291 && off==0x300000+((index-3)%144)*4096);
            if (calls==fail) return nullptr;
            auto &page=pages[index<3 ? index : 3];
            if (index>3) {
                assert(page.acquired && page.unmapped && page.released);
                page.unmapped=page.released=false;
            }
            if (index>=3) {
                std::memcpy(page.words,rom+(off-0x300000),4096);
#ifdef ORCHARD_BOARD_AUDIT
                if (change==calls) page.words[changedWord]^=1;
#else
                if (change==calls) page.words[1023]^=1;
#endif
            }
            page.physical=base+off;
            page.acquired=true;
            if (calls==failedDrop) page.fail=true;
            return &page;
        }
#endif
        if (inventory) assert(calls<3 && off==survey[calls]);
        else if (routing) assert(calls<3 && off==routes[calls]);
        else if (topology) assert(calls<6 && off==offsets[calls]);
        else assert(calls<2 && off==calls*0x100000);
        assert(mode==(kIOMapAnywhere|kIOMapUnique|kIOMapReadOnly|kIOMapInhibitCache));
        auto &page=pages[calls++];
        if (calls==fail) return nullptr;
        page.physical=base+off;
        page.acquired=true;
        return &page;
    }
};
class IOPCIDevice : public IOService {
public:
#if defined(ORCHARD_COLD_WATCH) || defined(ORCHARD_POWER_VISIT)
    IOService *subscriber=nullptr;
    IOPMPowerFlags interestResult=kIOPMDeviceUsable;
    int removeResult=kIOReturnSuccess;
    void *watch=nullptr;
    void (*duringInterest)(void *,IOService *,IOPCIDevice *)=nullptr;
    IOPMPowerFlags registerInterestedDriver(IOService *owner) {
        assert(!subscriber && owner && owner->getProvider()==this);
        if (interestResult) subscriber=owner;
        if (duringInterest) duringInterest(watch,owner,this);
        return interestResult;
    }
    int deRegisterInterestedDriver(IOService *owner) {
        assert(subscriber==owner && owner);
#ifdef ORCHARD_POWER_VISIT
        if (transition) transition(4);
#endif
        if (removeResult==kIOReturnSuccess) subscriber=nullptr;
        return removeResult;
    }
#endif
    IOService *client=nullptr;
    IOMapper *parent=nullptr;
    IODeviceMemory bar;
    unsigned checks=0,loseAt=0,revision=0x030200a1,power=0,command=2;
#if defined(ORCHARD_RECORD_WINDOW) || defined(ORCHARD_POWER_VISIT)
    unsigned capabilityID=1,decodedBase=0xe0000000;
#endif
#ifdef ORCHARD_POWER_VISIT
    unsigned opens=0,closes=0,enables=0,disables=0,acks=0;
    bool busy=false,foreignDecode=false,stuck=false;
    IODeviceMemory *replacement=nullptr;
    void (*transition)(unsigned)=nullptr;
    bool open(IOService *x) {
        assert(x && !client && !opens && !(command&6));
        ++opens;
        if (busy) return false;
        client=x;
        if (transition) transition(0);
        return true;
    }
    void close(IOService *x) {
        assert(x && x==client && !closes);
        ++closes;
        client=nullptr;
        if (transition) transition(3);
    }
    bool setMemoryEnable(bool enable) {
        assert(client && !(command&~0x402u));
        if (enable && foreignDecode) command|=2;
        const bool previous=command&2;
        if (enable) {
            assert(!enables);
            ++enables;
            command|=2;
        } else {
            assert(enables==1 && previous && !foreignDecode && !disables);
            ++disables;
            if (!stuck) command&=~2u;
        }
        if (transition) transition(enable ? 1 : 2);
        return previous;
    }
    int acknowledgePowerChange(IOService *x) {
        assert(x && x->provider==this && !client && !acks);
        ++acks;
        return kIOReturnSuccess;
    }
#endif
#ifdef ORCHARD_PMU_STATUS
    uint64_t *statusEpoch=nullptr;
    unsigned statusCalls=0,revokeAt=0,afterLoss=0;
    void (*onAccess)()=nullptr;
    void statusAccess() {
        if (statusEpoch && *statusEpoch!=7) ++afterLoss;
        if (++statusCalls==revokeAt && statusEpoch) ++*statusEpoch;
        if (onAccess) onAccess();
    }
#endif
#ifdef ORCHARD_PMU_POLL
    uint16_t capabilities[128]{};
    unsigned status=16,header=0,head=0x60,inspect=0,disturb=0;
#ifdef ORCHARD_NESTED_POLL
    unsigned reads=0,searches=0,badSearch=0;
#ifdef ORCHARD_NESTED_LOAD
    uint32_t observedBar=0xe0000000;
#endif
#endif
#ifdef ORCHARD_PMU_DECODE
    void *decodeOwner=nullptr;
    void (*changeCommand)(IOPCIDevice &,uint16_t)=nullptr;
    void configWrite16(unsigned reg,uint16_t next) {
        assert(reg==4 && changeCommand);
        changeCommand(*this,next);
    }
#endif
#endif
#ifdef ORCHARD_PMU_HOST
    int vector=2,kind=0x10000,interruptStatus=0;
    int getInterruptType(int index,int *out) {
        if (index!=vector) return -1;
        *out=kind;
        return interruptStatus;
    }
#endif
    unsigned changeAt=0;
    uint32_t *changeWord=nullptr;
    uint64_t *changeEpoch=nullptr;
#ifdef ORCHARD_COPY_CARD
    void *model=nullptr;
    IODeviceMemory *alternate=nullptr;
#ifdef ORCHARD_COLD_OPEN
    IODeviceMemory *lateBar=nullptr;
    unsigned replaceAt=0;
#endif
    unsigned (*event)(void *,bool)=nullptr;
    bool (*leadEvent)(void *,bool)=nullptr;
    void *driver=nullptr;
    bool (*lifetime)(void *,unsigned)=nullptr;
    void *powerContext=nullptr;
    void (*powerNotice)(void *,unsigned)=nullptr;
    int (*powerAnswer)(void *,IOService *)=nullptr;
    int acknowledgePowerChange(IOService *observer) {
        assert(powerContext && powerAnswer && !client && !(command&6));
        return powerAnswer(powerContext,observer);
    }
    void notify(unsigned stage) {
        if (powerNotice) powerNotice(powerContext,stage);
    }
    bool open(IOService *x) {
        assert(x && !client && lifetime && driver);
        if (!lifetime(driver,0)) return false;
        client=x;
        return true;
    }
    void close(IOService *x) {
        assert(x && client==x && lifetime && driver);
        client=nullptr;
        lifetime(driver,3);
    }
    bool setMemoryEnable(bool on) {
        assert(client && lifetime && driver);
        return lifetime(driver,on ? 1 : 2);
    }
    bool setBusLeadEnable(bool on) {
        assert(leadEvent && model);
        return leadEvent(model,on);
    }
#endif
    bool isOpen(IOService *x=nullptr) {
#ifdef ORCHARD_COPY_CARD
        if (event) event(model,false);
#endif
        return x ? x==client : client!=nullptr;
    }
    IOMapper *copyProperty(const char *name) {
        assert(!strcmp(name,"iommu-parent"));
        if (++checks==changeAt) {
            if (changeWord) *changeWord^=1;
            if (changeEpoch) ++*changeEpoch;
        }
        if (checks==loseAt || !parent) return nullptr;
        ++parent->refs;
        return parent;
    }
    unsigned getBusNumber() {
#ifdef ORCHARD_PMU_STATUS
        statusAccess();
#endif
        return 2;
    }
    unsigned getDeviceNumber() {
#ifdef ORCHARD_PMU_STATUS
        statusAccess();
#endif
        return 0;
    }
    unsigned getFunctionNumber() {
#ifdef ORCHARD_PMU_STATUS
        statusAccess();
#endif
        return 0;
    }
    bool findPCICapability(unsigned cap,UInt8 *pos) {
#ifdef ORCHARD_NESTED_POLL
        if (++searches==badSearch) { *pos=0x68; return true; }
#endif
#ifdef ORCHARD_PMU_STATUS
        statusAccess();
#endif
        assert(cap==1); *pos=0x60; return true;
    }
    unsigned configRead8(unsigned reg) {
#ifdef ORCHARD_NESTED_POLL
        ++reads;
#endif
#ifdef ORCHARD_PMU_STATUS
        statusAccess();
#endif
#ifdef ORCHARD_PMU_POLL
        if (reg==14) return header;
        if (reg==0x34) return head;
#endif
        assert(reg==0x60);
#ifdef ORCHARD_RECORD_WINDOW
        return capabilityID;
#else
        return 1;
#endif
    }
    unsigned configRead16(unsigned reg) {
#ifdef ORCHARD_NESTED_POLL
        ++reads;
#endif
#ifdef ORCHARD_PMU_STATUS
        statusAccess();
#endif
#ifdef ORCHARD_PMU_POLL
        if (reg==6) {
            if (++inspect==disturb) capabilities[0x6a/2]|=1;
            return status;
        }
        if (reg>=0x40 && reg!=0x64) {
            assert(reg<=0xfe && !(reg&1));
            return capabilities[reg/2];
        }
#endif
#ifdef ORCHARD_COPY_CARD
        if (!reg && event) return event(model,true);
#endif
        assert(reg==4 || reg==0x64);
        return reg==4 ? command : power;
    }
    unsigned configRead32(unsigned reg) {
#ifdef ORCHARD_NESTED_POLL
        ++reads;
        if (reg==4) {
            if (++inspect==disturb) capabilities[0x6a/2]|=1;
            return command|(status<<16);
        }
        if (reg>=0x40) {
            assert(reg<=0xfc && !(reg&3));
            return capabilities[reg/2]|(unsigned(capabilities[reg/2+1])<<16);
        }
#endif
#ifdef ORCHARD_PMU_STATUS
        statusAccess();
#endif
        switch (reg) {
        case 0: return 0x1c2010de;
        case 8: return revision;
#ifdef ORCHARD_NESTED_LOAD
        case 16: return observedBar;
#elif defined(ORCHARD_RECORD_WINDOW) || defined(ORCHARD_POWER_VISIT)
        case 16: return decodedBase;
#else
        case 16: return 0xe0000000;
#endif
        case 44: return 0x00241414;
        default: assert(false); return 0;
        }
    }
    IODeviceMemory *getDeviceMemoryWithRegister(unsigned reg) {
#ifdef ORCHARD_PMU_STATUS
        statusAccess();
#endif
        assert(reg==16);
#ifdef ORCHARD_POWER_VISIT
        if (replacement && enables) return replacement;
#endif
#ifdef ORCHARD_COLD_OPEN
        if (lateBar && checks==replaceAt) return lateBar;
#endif
#ifdef ORCHARD_COPY_CARD
        if (alternate) return alternate;
#endif
        return &bar;
    }
};
