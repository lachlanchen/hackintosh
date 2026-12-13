// Exercise the real HubCapture.inc with BigSurface's packed command layout.
// Substitute the clock, workloop gate, registry storage and command transport.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "../battery/PackCapture.hpp"

using UInt8 = uint8_t;
using UInt16 = uint16_t;
#define helpers_hpp
#include "SerialProtocol.h"
#define SSH_REQID_MIN (SSH_TC_COUNT+1)
static_assert(sizeof(SurfaceSerialCommand)==8);
static_assert(SSH_TC_BAT==orchard_battery::battery && SSH_TID_PRIMARY==orchard_battery::primary);
static_assert(SSH_CID_BAT_STA==orchard_battery::sta && SSH_CID_BAT_BIX==orchard_battery::bix &&
              SSH_CID_BAT_BST==orchard_battery::bst);

using IOReturn=int;
constexpr int kIOReturnSuccess=0, kIOReturnNotReady=1, kIOReturnNotPrivileged=2,
              kIOReturnBadArgument=3, kIOReturnUnsupported=4, kIOReturnBusy=5, kIOReturnNoResources=6;
static uint64_t now;
static uint64_t mach_absolute_time() { return now; }
static void absolutetime_to_nanoseconds(uint64_t v,uint64_t *p) { *p=v; }
static unsigned step, fail, live;
static bool fault() { return ++step==fail; }

struct OSObject {
    unsigned refs=1;
    OSObject() { ++live; }
    virtual ~OSObject() { --live; }
    void release() { assert(refs); if (!--refs) delete this; }
};
static OSObject yes,no;
static OSObject *kOSBooleanTrue=&yes, *kOSBooleanFalse=&no;
struct OSNumber : OSObject {
    uint32_t value;
    static OSNumber *withNumber(uint32_t v,int bits) {
        assert(bits==32);
        if (fault()) return nullptr;
        auto n=new OSNumber;
        n->value=v;
        return n;
    }
};
struct OSDictionary : OSObject {
    std::map<std::string,OSObject *> fields;
    ~OSDictionary() { for (auto &item:fields) item.second->release(); }
    static OSDictionary *withCapacity(unsigned) { return fault()?nullptr:new OSDictionary; }
    size_t getCount() const { return fields.size(); }
    OSObject *getObject(const char *name) {
        auto it=fields.find(name);
        return it==fields.end()?nullptr:it->second;
    }
    bool setObject(const char *name,OSObject *item) {
        if (fault()) return false;
        assert(item && !getObject(name));
        ++item->refs;
        fields[name]=item;
        return true;
    }
};
struct OSArray : OSObject {
    std::vector<OSDictionary *> rows;
    ~OSArray() { for (auto row:rows) row->release(); }
    static OSArray *withCapacity(unsigned n) { assert(n==2); return fault()?nullptr:new OSArray; }
    bool setObject(OSDictionary *row) {
        if (fault()) return false;
        ++row->refs;
        rows.push_back(row);
        return true;
    }
};

static bool admin=true;
struct IOUserClient {
    static int clientHasPrivilege(int,int) { return admin?0:1; }
};
constexpr int kIOClientPrivilegeAdministrator=1;
static int current_task() { return 0; }
struct IOService {
    IOReturn setProperties(OSObject *) { return kIOReturnUnsupported; }
};
struct SurfaceSerialHubDriver;
struct Gate {
    SurfaceSerialHubDriver *owner;
    IOReturn runAction(IOReturn (SurfaceSerialHubDriver::*fn)()) { return (owner->*fn)(); }
};
#define OSDynamicCast(T,obj) dynamic_cast<T *>(obj)
#define OSMemberFunctionCast(type,owner,fn) fn

struct SurfaceSerialHubDriver : IOService {
    Gate gate{this}, *command_gate=&gate;
    bool awake=true, inactive=false, marked=true, events=true, orchardPublished=false;
    uint64_t orchardStartNS=0, stamp=0;
    orchard_battery::Capture orchardCapture{};
    std::string state;
    OSArray *result=nullptr;
    unsigned sent=0;
    SurfaceSerialCommand last{};
    ~SurfaceSerialHubDriver() { if (result) result->release(); }
    bool isInactive() const { return inactive; }
    OSObject *getProperty(const char *key) {
        if (!std::strcmp(key,"OrchardPackEvents")) return events?kOSBooleanTrue:nullptr;
        assert(!std::strcmp(key,"OrchardSB2BatteryTrial"));
        return marked?kOSBooleanTrue:nullptr;
    }
    void removeProperty(const char *key) {
        if (!std::strcmp(key,"OrchardPacks")) {
            if (result) result->release();
            result=nullptr;
        } else if (!std::strcmp(key,"OrchardPackSampleNS")) stamp=0;
        else { assert(!std::strcmp(key,"OrchardPackState")); state.clear(); }
    }
    bool setProperty(const char *key,const char *v) {
        assert(!std::strcmp(key,"OrchardPackState"));
        if (fault()) return false;
        state=v;
        return true;
    }
    bool setProperty(const char *key,uint64_t v,int width) {
        assert(!std::strcmp(key,"OrchardPackSampleNS") && width==64);
        if (fault()) return false;
        stamp=v;
        return true;
    }
    bool setProperty(const char *key,OSArray *rows) {
        assert(!std::strcmp(key,"OrchardPacks") && !result);
        if (fault()) return false;
        ++rows->refs;
        result=rows;
        return true;
    }

    uint16_t sendCommand(UInt8 category,UInt8 target,UInt8 pack,UInt8 cmd,UInt8 *p,UInt16 size,bool seq) {
        assert(awake && !inactive && !p && !size && seq);
        assert(category==SSH_TC_BAT && target==SSH_TID_PRIMARY && (pack==1 || pack==2));
        assert(cmd==SSH_CID_BAT_STA || cmd==SSH_CID_BAT_BIX || cmd==SSH_CID_BAT_BST);
        if (fault()) return 0;
        ++sent;
        last.type=SSH_PAYLOAD_TYPE_COMMAND;
        last.target_category=category;
        last.target_id_in=target;
        last.instance_id=pack;
        last.request_id=uint16_t(SSH_REQID_MIN+sent);
        last.command_id=cmd;
        return last.request_id;
    }
    IOReturn setProperties(OSObject *);
    IOReturn orchardStartRead();
    IOReturn orchardSendRead();
    void orchardInvalidate(const char *);
    bool orchardReply(const SurfaceSerialCommand *,const UInt8 *,size_t);
    void reply() {
        assert(orchardCapture.active && orchardCapture.pending==last.request_id);
        auto c=last;
        UInt8 bytes[119]{};
        unsigned size=0;
        switch(c.command_id) {
            case SSH_CID_BAT_STA: size=4; bytes[0]=0x1f; break;
            case SSH_CID_BAT_BIX:
                size=119; bytes[5]=200; bytes[9]=160;
                std::memcpy(bytes+61,"not-for-publication",19);
                break;
            case SSH_CID_BAT_BST: size=16; bytes[8]=UInt8(c.instance_id*50); break;
            default: assert(false);
        }
        assert(orchardReply(&c,bytes,size));
    }
    void event(UInt8 tc,UInt8 cid,UInt8 slot=0) {
        SurfaceSerialCommand c{};
        c.type=SSH_PAYLOAD_TYPE_COMMAND;
        c.target_category=tc;
        c.target_id_in=1;
        c.instance_id=slot;
        c.request_id=tc;
        c.command_id=cid;
        assert(!orchardReply(&c,nullptr,0)); // must still reach the normal event listeners
    }
};

#define ORCHARD_BATTERY_HOST_TEST
#include "../battery/HubCapture.inc"

static void finish(SurfaceSerialHubDriver &h) {
    for (unsigned i=0;i<8 && h.orchardCapture.active;++i) h.reply();
    assert(!h.orchardCapture.active);
}

int main() {
    now=1;
    OSDictionary call;
    assert(call.setObject("OrchardReadPacks",kOSBooleanTrue));
    unsigned steps;
    {
        SurfaceSerialHubDriver h;
        admin=false;
        assert(h.setProperties(&call)==kIOReturnNotPrivileged);
        admin=true;
        h.marked=false;
        assert(h.setProperties(&call)==kIOReturnUnsupported);
        h.marked=true;
        h.events=false;
        assert(h.setProperties(&call)==kIOReturnUnsupported);
        h.events=true;
        h.awake=false;
        assert(h.setProperties(&call)==kIOReturnNotReady && !h.sent);
        h.awake=true;
        step=0;
        assert(h.setProperties(&call)==kIOReturnSuccess);
        finish(h);
        steps=step;
        assert(h.sent==8 && h.state=="complete" && h.stamp==now && h.result->rows.size()==2);
        for (unsigned i=0;i<2;++i) {
            auto &row=*h.result->rows[i];
            assert(row.getCount()==9 && row.getObject("Present")==kOSBooleanTrue);
            assert(dynamic_cast<OSNumber *>(row.getObject("Remaining"))->value==(i+1)*50);
        }
        h.event(SSH_TC_HID,SSH_EVENT_CID_HID_INPUT);
        assert(h.state=="complete");
        h.event(SSH_TC_BAT,SSH_EVENT_CID_BAT_BIX,2);
        if (h.state=="complete") {
            std::puts("FAIL: published sample survived a slot-2 battery change");
            return 1;
        }
        assert(h.state=="changed" && !h.result && !h.stamp);
    }
    assert(steps>8);
    unsigned interrupted=0;
    for (UInt8 cmd:{SSH_EVENT_CID_BAT_BIX, SSH_EVENT_CID_BAT_BST, SSH_EVENT_CID_BAT_PSR, 0}) {
        for (UInt8 slot:{0,1,2}) for (unsigned after=0;after<=8;++after) {
            SurfaceSerialHubDriver h;
            assert(h.setProperties(&call)==kIOReturnSuccess);
            for (unsigned i=0;i<after;++i) h.reply();
            const auto count=h.sent;
            auto old=h.last;
            h.event(SSH_TC_HID,SSH_EVENT_CID_HID_INPUT);
            h.event(SSH_TC_BAT,0x5a);
            assert(h.state==(after==8?"complete":"pending"));
            h.event(cmd?SSH_TC_BAT:SSH_TC_BAS,cmd,slot);
            assert(!h.orchardCapture.active && !h.orchardPublished);
            assert(h.state=="changed" && !h.result && !h.stamp);
            assert(!h.orchardReply(&old,nullptr,0) && h.sent==count);
            now+=4999999999ull;
            assert(h.setProperties(&call)==kIOReturnBusy && h.sent==count);
            ++now;
            assert(h.setProperties(&call)==kIOReturnSuccess);
            assert(!h.orchardReply(&old,nullptr,0) && h.state=="pending");
            finish(h);
            assert(h.state=="complete" && h.stamp==now && h.sent==count+8);
            h.orchardInvalidate(nullptr);
            assert(h.state.empty() && !h.stamp && !h.result);
            ++interrupted;
        }
    }
    for (unsigned after=0;after<8;++after) for (unsigned kind=0;kind<4;++kind) {
        SurfaceSerialHubDriver h;
        assert(h.setProperties(&call)==kIOReturnSuccess);
        for (unsigned i=0;i<after;++i) h.reply();
        auto c=h.last;
        if (!kind) now+=2000000001ull;
        if (kind==1) h.awake=false;
        if (kind==2) h.inactive=true;
        assert(h.orchardReply(&c,nullptr,0));
        assert(h.state==(kind==3?"invalid-reply":"expired"));
        assert(!h.result && !h.stamp && !h.orchardCapture.active && h.sent==after+1);
    }
    for (fail=1;fail<=steps;++fail) {
        SurfaceSerialHubDriver h;
        step=0;
        h.setProperties(&call);
        finish(h);
        assert(step>=fail && h.state!="complete" && !h.result && !h.stamp && !h.orchardPublished);
    }
    fail=0;
    assert(live==3 && yes.refs==2 && no.refs==1);
    std::printf("Hub: %u power/base events, 32 incomplete reads, %u injected failures. No controller access.\n",
                interrupted,steps);
}
