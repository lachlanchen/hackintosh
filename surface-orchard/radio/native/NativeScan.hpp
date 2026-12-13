// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <WCL/WCL.hpp>

namespace orchard::wifi {
using AirportWCL::BeaconMetadata;
static_assert(sizeof(BeaconMetadata)==64 && offsetof(BeaconMetadata, flags)==60,
              "Only the Sequoia WCL layout is supported");

enum class Security : uint8_t { unknown, open, wpa2 };
constexpr size_t MaxIE=0x800;
constexpr unsigned MaxSites=200;

// Sequoia WCL capability 46 (byte 5, bit 6) opts in to scan-done events.
// This station emits 201/237. It does not provide a peer or AP role.
inline void stationCapabilities(uint8_t (&bits)[19]) {
    memset(bits,0,sizeof(bits));
    bits[0]=0x08; // CCMP
    bits[1]=0x40; // WPA2
    bits[5]=0x40;
}

// Also works in the standalone test SDK. Volatile writes survive optimization.
inline void eraseJoin(AirportWCL::JoinRequest &join) {
    auto bytes=reinterpret_cast<volatile uint8_t *>(&join);
    for (size_t i=0;i<sizeof(join);++i) bytes[i]=0;
}

inline bool address(const uint8_t *p) {
    return p && !(p[0]&1) && (p[0]|p[1]|p[2]|p[3]|p[4]|p[5]);
}

inline bool supportedBand(unsigned channel) {
    return (channel>=1 && channel<=14) || (channel>=36 && channel<=64 && !(channel%4)) ||
           (channel>=100 && channel<=144 && !(channel%4)) ||
           (channel>=149 && channel<=165 && channel%4==1);
}

struct ChannelPlan {
    uint8_t channels[166];
    uint8_t country[2];
    bool known() const {
        return country[0]>='A' && country[0]<='Z' && country[1]>='A' && country[1]<='Z';
    }
    bool allowed(unsigned ch) const {
        return supportedBand(ch) && (channels[ch]&0x81)==1;
    }
    bool passive(unsigned ch) const { return allowed(ch) && (channels[ch]&6); }
    bool dfs(unsigned ch) const { return allowed(ch) && (channels[ch]&4); }
    bool fill(AirportWCL::ChannelInfo &out) const {
        memset(&out,0,sizeof(out));
        if (known()) memcpy(out.country,country,sizeof(country));
        for (unsigned ch=1;ch<sizeof(channels);++ch) {
            if (!allowed(ch)) continue;
            auto &entry=out.channels[out.count++];
            entry.channel=uint8_t(ch);
            entry.channelSpec=uint16_t(ch | (ch>14 ? 0xd000 : 0x1000));
            entry.flags=uint8_t((dfs(ch)?2:0) | (passive(ch)?4:0));
        }
        return out.count!=0;
    }
    bool fill(AirportWCL::NativeChannelInfo &out) const {
        memset(&out,0,sizeof(out));
        if (known()) memcpy(out.country,country,sizeof(country));
        for (unsigned ch=1;ch<sizeof(channels);++ch) {
            if (allowed(ch) && !AirportWCL::appendChannel(out,ch,ch>14,dfs(ch),passive(ch),false,false))
                return false;
        }
        return out.count!=0;
    }
};

struct Sweep {
    uint8_t types[166];
    bool preserve;
    bool select(const ChannelPlan &plan,const AirportWCL::ScanRequest &request) {
        bool any=false;
        preserve=false;
        memset(types,0,sizeof(types));
        if (request.type<1 || request.type>4) return false;
        for (unsigned ch=1;ch<sizeof(types);++ch) {
            if (!plan.allowed(ch) || !AirportWCL::scanChannelSelected(
                    request.channels,request.channelCount!=0,ch)) continue;
            types[ch]=request.type==2 || plan.passive(ch) ? 2 : 1;
            any=true;
        }
        return any;
    }
};

// WCL splits a single discovery pass into several disjoint channel requests.
// Keep MLAN's *existing* bounded arena, not a second copy of the beacon data.
// A new pass, changed target or overlapping channel always starts empty.
struct ScanWindow {
    AirportWCL::ScanRequest visible{};
    uint64_t firstMS=0;
    bool valid=false;

    bool extends(const AirportWCL::ScanRequest &r,const Sweep &s,uint64_t now) const {
        if (!valid || now<firstMS || now-firstMS>=10000 || !r.channelCount ||
            r.ssidLength>sizeof(r.ssid) || r.ssidLength!=visible.ssidLength ||
            memcmp(r.ssid,visible.ssid,r.ssidLength) ||
            memcmp(r.bssid,visible.bssid,sizeof(r.bssid))) return false;
        for (unsigned ch=1;ch<sizeof(s.types);++ch)
            if (s.types[ch] && AirportWCL::scanChannelSelected(visible.channels,true,ch)) return false;
        return true;
    }

    void begin(const AirportWCL::ScanRequest &r,Sweep &s,uint64_t now) {
        s.preserve=extends(r,s,now);
        if (!s.preserve) {
            firstMS=now;
            visible=r;
            memset(visible.channels,0,sizeof(visible.channels));
            visible.channelCount=0;
        }
        valid=false; // not joinable until the entire command and readback finish
        for (unsigned ch=1;ch<sizeof(s.types);++ch) if (s.types[ch]) {
            visible.channels[ch/8]|=uint8_t(1U<<(ch%8));
            ++visible.channelCount;
        }
    }

    bool joinable(uint64_t now) const {
        // Menu selection and password entry can take longer than discovery.
        // requestConnect independently scans and checks the exact peer again.
        return valid && now>=firstMS && now-firstMS<60000;
    }
};

inline bool ccmpPersonal(const uint8_t *rsn, size_t n) {
    // Strict subset of RSN v1. The firmware join path uses CCMP/PSK only.
    static const uint8_t suite[] = {1,0, 0,15,172,4, 1,0, 0,15,172,4, 1,0, 0,15,172,2};
    if (!rsn || n<sizeof(suite) || memcmp(rsn,suite,sizeof(suite))) return false;
    if (n==18) return true;
    if (n<20 || (rsn[18]&0x40)) return false; // Protected management frames required.
    if (n==20) return true;
    if (n<22 || AirportWCL::read16(rsn+20)) return false;
    return n==22 || (n==26 && !memcmp(rsn+22,"\x00\x0f\xac\x06",4));
}

struct Beacon {
    BeaconMetadata meta;
    uint8_t elements[MaxIE];
    size_t bytes() const { return sizeof(meta)+meta.ieLength; }

    Security security() const {
        if (meta.ieLength>sizeof(elements)) return Security::unknown;
        bool secure=false, rsn=false;
        for (size_t at=0;at<meta.ieLength;) {
            if (meta.ieLength-at<2) return Security::unknown;
            const unsigned type=elements[at], n=elements[at+1];
            at+=2;
            if (n>meta.ieLength-at) return Security::unknown;
            if (type==48) {
                if (rsn || !ccmpPersonal(elements+at,n)) return Security::unknown;
                rsn=true;
            }
            if (type==221 && n>=4 && !memcmp(elements+at,"\x00\x50\xf2\x01",4)) secure=true;
            at+=n;
        }
        if (!(meta.capability&0x10)) return !secure && !rsn ? Security::open : Security::unknown;
        return rsn && !secure ? Security::wpa2 : Security::unknown;
    }

    bool selected(const AirportWCL::JoinRequest &request) const {
        if (!meta.ssidLength || meta.ssidLength>32 || request.ssidLength!=meta.ssidLength ||
            !address(request.bssid) || memcmp(request.bssid,meta.bssid,6) ||
            memcmp(request.ssid,meta.ssid,meta.ssidLength) ||
            (request.channelSpec && request.channelSpec!=meta.channelSpec)) return false;
        using Auth=AirportWCL::LegacyAuth;
        const auto auth=AirportWCL::classifyLegacyAuth(request);
        if (auth==Auth::Open) return security()==Security::open && !request.rsnLength;
        if (auth!=Auth::Personal || request.upperAuth!=8 || security()!=Security::wpa2) return false;
        return !request.rsnLength || (request.rsn[0]==48 &&
               ccmpPersonal(request.rsn+2,request.rsnLength-2));
    }

    bool matches(const AirportWCL::ScanRequest &request) const {
        if (request.ssidLength && (request.ssidLength>32 || request.ssidLength!=meta.ssidLength ||
            memcmp(request.ssid,meta.ssid,request.ssidLength))) return false;
        if (address(request.bssid) && memcmp(meta.bssid,request.bssid,6)) return false;
        return AirportWCL::scanChannelSelected(request.channels,request.channelCount!=0,meta.channel);
    }
};
static_assert(offsetof(Beacon,elements)==sizeof(BeaconMetadata),"contiguous WCL scan message");

// Store only the valid frame body, never the firmware descriptor or its pointers.
// The first twelve bytes are timestamp, interval and capability (not IEs).
inline bool parse(Beacon &out, const uint8_t *bssid, const uint8_t *ssid, unsigned length,
                  unsigned channel, int signal, const uint8_t *body, size_t n) {
    out.meta={};
    if (!address(bssid) || !ssid || !length || length>32 || !supportedBand(channel) ||
        !body || n<14 || n>MaxIE+12 || signal>=0 || signal< -127) return false;
    const uint16_t capability=AirportWCL::read16(body+10);
    const uint16_t interval=AirportWCL::read16(body+8);
    if (!interval || (capability&3)!=1) return false; // infrastructure BSS only
    bool found=false;
    for (size_t at=12;at<n;) {
        if (n-at<2) return false;
        const unsigned type=body[at], size=body[at+1];
        at+=2;
        if (size>n-at) return false;
        if (type==0) {
            if (found || size!=length || memcmp(body+at,ssid,length)) return false;
            found=true;
        }
        if (type==3 && (size!=1 || body[at]!=channel)) return false;
        at+=size;
    }
    if (!found) return false;
    auto &m=out.meta;
    m.channelSpec=uint16_t(channel | (channel>14 ? 0xd000 : 0x1000));
    m.channel=uint8_t(channel);
    m.rssi=signal;
    m.capability=capability;
    m.interval=interval;
    m.ssidLength=uint8_t(length);
    memcpy(m.ssid,ssid,length);
    memcpy(m.bssid,bssid,6);
    m.flags=AirportWCL::SSIDPresent|AirportWCL::RSSIValid;
    m.ieLength=uint32_t(n-12);
    memcpy(out.elements,body+12,m.ieLength);
    return true;
}

// Both offsets are relative to MLAN's live beacon arena. Do not form a
// pointer outside that allocation, including for malformed firmware lengths.
inline bool within(const uint8_t *base, size_t capacity, const uint8_t *end,
                   const uint8_t *data, size_t n) {
    const auto b=reinterpret_cast<uintptr_t>(base), e=reinterpret_cast<uintptr_t>(end);
    const auto p=reinterpret_cast<uintptr_t>(data);
    return base && capacity && e>=b && e-b<=capacity && p>=b && p<e && n<=e-p;
}
}
