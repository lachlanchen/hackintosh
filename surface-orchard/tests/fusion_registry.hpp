// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifdef KERNEL
#error "Host registry only"
#endif
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
using UInt8=uint8_t;

#define OSDynamicCast(kind,obj) dynamic_cast<kind *>(obj)
#define OSSafeReleaseNULL(obj) do { if (obj) (obj)->release(); obj=nullptr; } while (0)
struct OSObject {
    unsigned refs=0;
    virtual ~OSObject() { assert(!refs); }
    void retain() { ++refs; }
    void release() { assert(refs); --refs; }
};
inline OSObject yes,no;
inline auto *const kOSBooleanTrue=&yes;
inline auto *const kOSBooleanFalse=&no;
inline const char *const gIOServicePlane="IOService";
struct OSNumber : OSObject {
    uint64_t number;
    explicit OSNumber(uint64_t n):number(n) {}
    uint64_t unsigned64BitValue() const { return number; }
};
struct OSString : OSObject {
    std::string text;
    explicit OSString(const char *s):text(s) {}
    bool isEqualTo(const char *s) const { return text==s; }
};
struct OSData : OSObject {
    uint8_t byte=1;
    bool isEqualTo(const void *p,size_t n) const { return n==1 && !memcmp(p,&byte,1); }
};
struct OSDictionary : OSObject {};
struct OSIterator : OSObject {
    unsigned pos=0;
    OSObject *items[2]{};
    bool valid=true;
    OSObject *getNextObject() { return pos<2 ? items[pos++] : nullptr; }
    bool isValid() const { return valid; }
};
struct IORegistryEntry : OSObject {
    uint64_t serial=17;
    uint64_t getRegistryEntryID() const { return serial; }
    std::map<std::string,OSObject *> props;
    IORegistryEntry *parent=nullptr;
    void (*afterCopy)(IORegistryEntry &,const char *)=nullptr;
    OSObject *getProperty(const char *key) {
        auto it=props.find(key);
        return it==props.end() ? nullptr : it->second;
    }
    OSObject *copyProperty(const char *key) {
        auto *p=getProperty(key);
        if (p) p->retain();
        if (afterCopy) afterCopy(*this,key);
        return p;
    }
    IORegistryEntry *copyParentEntry(const char *plane) {
        assert(plane==gIOServicePlane);
        if (parent) parent->retain();
        return parent;
    }
};
struct IOService : IORegistryEntry {
    bool inactive=false;
    IOService *provider=nullptr;
    inline static OSDictionary lookup;
    inline static OSIterator iterator;
    inline static bool match=true,found=true;
    static OSDictionary *serviceMatching(const char *kind) {
        assert(!strcmp(kind,"OrchardGP106Qualification") || !strcmp(kind,"MarvellW8897Controller"));
        if (!match) return nullptr;
        lookup.retain();
        return &lookup;
    }
    static OSIterator *getMatchingServices(OSDictionary *key) {
        assert(key==&lookup && lookup.refs==1 && !iterator.refs);
        if (!found) return nullptr;
        iterator.retain();
        iterator.pos=0;
        return &iterator;
    }
    IOService *getProvider() const { return provider; }
    bool isInactive() const { return inactive; }
};
struct IOPCIDevice : IOService {
    IOService *client=nullptr;
    unsigned bus=1,slot=0,function=0;
    unsigned getBusNumber() const { return bus; }
    unsigned getDeviceNumber() const { return slot; }
    unsigned getFunctionNumber() const { return function; }
    bool isOpen(const IOService *by=nullptr) const { return by ? by==client : client!=nullptr; }
};
struct IOMapper : IOService {
    inline static IOMapper *gSystem=nullptr;
    unsigned size=4096;
    bool vtd=true;
    bool metaCast(const char *name) const { return vtd && !strcmp(name,"AppleVTDDeviceMapper"); }
    unsigned getPageSize() const { return size; }
};
