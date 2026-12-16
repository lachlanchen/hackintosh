// SPDX-License-Identifier: GPL-2.0
// tools/replay_typecover.py inserts the same methods compiled into the candidate.
#include "TypingGate.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using UInt8 = unsigned char;
using UInt32 = unsigned;
using UInt64 = unsigned long long;
using AbsoluteTime = UInt64;
using IOReturn = int;
using IOHIDReportType = unsigned;
struct IOMemoryDescriptor {};
constexpr unsigned kIOHIDReportTypeInput = 0, kIOHIDValueOptionsFlagPrevious = 1;
constexpr unsigned kHIDPage_KeyboardOrKeypad = 7, kHIDPage_Consumer = 12;
constexpr unsigned kHIDUsage_Csmr_VolumeIncrement = 233, kHIDUsage_Csmr_VolumeDecrement = 234,
    kHIDUsage_Csmr_Mute = 226;
constexpr int kIOReturnInvalid = -1, kIOPMAckImplied = 0;
constexpr bool kOSBooleanTrue = true, kOSBooleanFalse = false;
#define EXPORT
#define OSDeclareDefaultStructors(...)
#define OSDefineMetaClassAndStructors(...)
#define OSDynamicCast(T, x) dynamic_cast<T*>(x)
#define CMP_ABSOLUTETIME(a, b) (*(a) != *(b))
static void IOSleep(int ms) { assert(ms == 10); }
static void clock_get_uptime(UInt64* t) { *t = 3000000000ULL; }
static void absolutetime_to_nanoseconds(AbsoluteTime t, UInt64* ns) { *ns = t * 10; }

struct Object { virtual ~Object() = default; };
struct OSNumber : Object {
    UInt64 n;
    explicit OSNumber(UInt64 value) : n(value) {}
    UInt64 unsigned64BitValue() const { return n; }
};
struct OSString : Object {
    const char* value = "USB";
    bool isEqualTo(const char* s) const { return !std::strcmp(s, value); }
};
struct OSArray : Object {
    std::vector<Object*> v;
    unsigned getCount() const { return v.size(); }
    Object* getObject(unsigned i) const { return i < v.size() ? v[i] : nullptr; }
};
struct IOService : Object {
    std::map<std::string, Object*> properties;
    int marker = -1;
    Object* getProperty(const char* k) { return properties[k]; }
    void setProperty(const char* k, bool value) {
        assert(!std::strcmp(k, "OrchardTypingGuard"));
        marker = value;
    }
};
constexpr UInt8 INPUT_MODE_TOUCHPAD = 3;
struct OSData : Object {
    static bool fail;
    static unsigned live;
    static OSData *withBytes(const UInt8 *p, unsigned n) {
        assert(p && n == 1 && *p == INPUT_MODE_TOUCHPAD && !live);
        if (fail) return nullptr;
        ++live;
        return new OSData;
    }
    void release() { assert(live == 1); --live; delete this; }
};
bool OSData::fail = false;
unsigned OSData::live = 0;
#define OSSafeReleaseNULL(x) do { if (x) (x)->release(); (x) = nullptr; } while (0)
struct IOHIDElement : Object {
    unsigned id, page, usage, current = 0, previous = 0;
    unsigned entered = 0, fallback = 0;
    AbsoluteTime stamp = 0;
    IOHIDElement(unsigned i, unsigned p, unsigned u) : id(i), page(p), usage(u) {}
    UInt32 getReportID() const { return id; }
    UInt32 getUsage() const { return usage; }
    UInt32 getUsagePage() const { return page; }
    AbsoluteTime getTimeStamp() const { return stamp; }
    UInt32 getValue(unsigned old = 0) const { return old ? previous : current; }
    void setDataValue(OSData *value) {
        assert(id == 7 && value && OSData::live == 1 && !OSData::fail);
        ++entered;
    }
    void setValue(unsigned value) {
        assert(id == 7 && value == INPUT_MODE_TOUCHPAD && !OSData::live && OSData::fail);
        ++fallback;
    }
};
struct Flag { bool down = false; bool value() const { return down; } };
struct VoodooI2CDigitiserTransducer : Object { Flag tip_switch, physical_button; };
struct VoodooI2CMultitouchEvent { UInt8 contact_count; OSArray* transducers; };
struct VoodooI2CMultitouchHIDEventDriver : IOService {
    struct {
        IOHIDElement *contact_count, *primaryButton, *input_mode;
        OSArray *transducers, *fingers;
        UInt8 current_contact_count = 1, current_report = 1, report_count = 1;
    } digitiser{};
    IOService* hid_device = nullptr;
    UInt64 last_multi_touch_event = 0, key_time = 0, max_after_typing = 400000000;
    unsigned decoded = 0, sent = 0, keys = 0, lastUsage = 0, lastValue = 0;
    bool ignore_all = false, awake = true, valid = true;
    bool readyForReports() const { return true; }
    virtual bool handleStart(IOService*) { return valid; }
    virtual IOReturn parseElements() { return 0; }
    virtual void handleInterruptReport(AbsoluteTime, IOMemoryDescriptor*, IOHIDReportType, UInt32);
    virtual void forwardReport(VoodooI2CMultitouchEvent, AbsoluteTime) { ++sent; }
    void handleDigitizerReport(AbsoluteTime, UInt32) { ++decoded; }
    void dispatchKeyboardEvent(AbsoluteTime, unsigned, unsigned usage, unsigned value) {
        ++keys;
        lastUsage = usage;
        lastValue = value;
    }
};
struct VoodooI2CPrecisionTouchpadHIDEventDriver : VoodooI2CMultitouchHIDEventDriver {
    bool ready = true;
    void enterPrecisionTouchpadMode();
    void handleInterruptReport(AbsoluteTime, IOMemoryDescriptor*, IOHIDReportType, UInt32) override;
    virtual IOReturn setPowerState(unsigned long, IOService*);
};

// PINNED CALLBACKS

void SurfaceTypeCoverHIDEventDriver::setKeyboardProperties() {}
IOReturn SurfaceTypeCoverHIDEventDriver::parseElements() { return 0; }

struct Pad : SurfaceTypeCoverHIDEventDriver {
    OSNumber vendor{1118}, product{2338}, delay{400};
    OSString bus;
    IOService hid;
    IOHIDElement key{1, 7, 4}, shift{1, 7, 225}, media{2, 12, 233}, play{3, 12, 205};
    IOHIDElement count{4, 13, 84}, click{4, 9, 1}, mode{7, 13, 82};
    OSArray elements, fingers;
    VoodooI2CDigitiserTransducer slots[5];
    Pad() {
        hid_device = &hid;
        hid.properties = {{"VendorID", &vendor}, {"ProductID", &product}, {"Transport", &bus}};
        properties["QuietTimeAfterTyping"] = &delay;
        keyboard.elements = &elements;
        elements.v = {&key, &shift, &media, &play};
        for (auto& s : slots) fingers.v.push_back(&s);
        digitiser = {&count, &click, &mode, &fingers, &fingers};
    }
    void start(bool expected = true) { assert(handleStart(&hid) && marker == expected); }
    static AbsoluteTime ticks(UInt64 ms) { return ms * 100000; }
    void send(UInt64 ms, unsigned id, unsigned type = 0) {
        handleInterruptReport(ticks(ms), nullptr, type, id);
    }
    void change(UInt64 ms, IOHIDElement& e, unsigned value) {
        e.previous = e.current;
        e.current = value;
        e.stamp = ticks(ms);
        send(ms, e.id);
    }
    void pad(UInt64 ms, unsigned tips, bool allowed, bool button = false) {
        const auto before = sent;
        count.current = tips;
        for (unsigned i = 0; i < 5; ++i) slots[i].tip_switch.down = i < tips;
        slots[0].physical_button.down = button;
        send(ms, 4);
        assert(sent == before + allowed);
    }
    IOReturn power(unsigned state, IOService* service) {
        return static_cast<VoodooI2CPrecisionTouchpadHIDEventDriver*>(this)->setPowerState(state, service);
    }
};

int main() {
    Pad p;
    p.start();
    for (unsigned id = 0; id < 256; ++id) {
        p.send(10, id);
        p.send(11, id, 1);
        p.send(12, id, 2);
    }
    assert(p.decoded == 1 && p.sent == 1 && !p.keys);
    p.change(100, p.shift, 1);
    p.change(101, p.media, 1);
    assert(p.lastUsage == 233 && p.lastValue == 1);
    p.change(102, p.play, 1);
    p.key.stamp = Pad::ticks(103);
    p.key.current = 1;
    p.send(104, 1); // stale
    assert(p.keys == 3 && p.decoded == 1);
    p.pad(105, 4, true);
    p.key.current = 0;
    p.change(110, p.key, 1);
    p.pad(120, 4, true); // already in a gesture
    p.pad(130, 0, true);
    p.pad(140, 1, false);
    p.change(500, p.key, 1); // duplicate down
    p.change(501, p.key, 0);
    assert(p.keys == 5 && p.lastUsage == 4 && !p.lastValue);
    p.pad(700, 3, false);
    p.pad(710, 0, true); // old contact_count, cleared tip switches
    p.pad(711, 1, true, true);
    p.change(712, p.key, 1);
    p.pad(713, 0, true, true); // mechanical drag continues without tips
    p.pad(714, 0, true);
    p.digitiser.current_contact_count = 0;
    p.pad(715, 0, false, true);
    p.pad(1100, 0, false, true);
    p.pad(1101, 0, true);
    p.pad(1111, 5, false);
    p.pad(1111, 0, true);
    p.pad(1112, 5, true); // exactly 400 ms
    p.pad(1113, 0, true);
    p.change(1200, p.key, 0);
    p.change(1201, p.key, 1);
    p.pad(1202, 2, false);
    assert(p.power(0, &p.hid) == kIOReturnInvalid);
    p.pad(1203, 2, false);
    assert(p.power(0, &p) == 0 && !p.awake);
    p.change(1204, p.key, 0);
    p.change(1205, p.key, 1);
    assert(p.power(1, &p) == 0 && p.awake && p.mode.entered == 1 && !OSData::live);
    p.pad(1206, 2, true);
    p.ignore_all = true;
    p.pad(1207, 2, false);
    p.change(1208, p.key, 0);
    assert(p.lastUsage == 4 && !p.lastValue);

    for (int i = 0; i < 16; ++i) {
        Pad q;
        switch (i) {
        case 0: q.product.n += 1ULL << 32; break;
        case 1: q.vendor.n++; break;
        case 2: q.bus.value = "I2C"; break;
        case 3: q.delay.n = 0; break;
        case 4: q.delay.n = 1001; break;
        case 5: q.properties.clear(); break;
        case 6: q.fingers.v.pop_back(); break;
        case 7: q.elements.v.push_back(nullptr); break;
        case 8: q.media.id = 32; break;
        case 9: q.media.id = 1; break;
        case 10: q.click.id++; break;
        case 11: q.mode.id++; break;
        case 12: q.count.id++; break;
        case 13: q.key.page = 12; break;
        case 14: q.media.page = 7; break;
        case 15: q.shift.page = 9; break;
        }
        q.start(false);
        q.change(100, q.key, 1);
        assert(q.keys == 1 && q.decoded == 1 && q.sent == 1);
        q.pad(101, 1, true);
    }
    Pad wake;
    wake.start();
    for (unsigned i = 0; i < 64; ++i) {
        const unsigned t = 5000 + i*500;
        OSData::fail = !(i & 1);
        wake.change(t, wake.key, 1);
        wake.pad(t+1, 1, false);
        wake.change(t+2, wake.key, 0);
        assert(!wake.power(0, &wake) && !wake.awake);
        assert(!wake.power(1, &wake) && wake.awake && wake.ready && !OSData::live);
        assert(!wake.power(1, &wake));
        assert(wake.mode.entered == (i+1)/2 && wake.mode.fallback == i/2+1);
        wake.pad(t+3, 1, true);
        wake.pad(t+4, 0, true);
    }
    std::puts("Type Cover precision mode: 32 normal wakes and 32 allocation fallbacks, no null reports");
    Pad bad;
    bad.valid = false;
    assert(!bad.handleStart(&bad.hid) && bad.marker == -1);
    std::puts("Type Cover replay: 768 report routes, 16 fallback layouts, typing, drag, media, gestures and wake passed");
}
