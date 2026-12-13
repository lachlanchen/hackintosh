// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <WCL/WCL.hpp>

namespace orchard::wifi {
// Read the additional 24G720 name list, not the legacy scan_multiple_data
// layout. This profile filters returned beacons only. Never forward saved
// names to the firmware or treat a short SSID as an association identity.
struct ScanTargets {
    static constexpr unsigned Max=10, Width=56, Offset=4892, Bytes=5456;
    static_assert(Offset+Max*Width+4==Bytes);
    uint8_t count;
    struct Name { uint8_t n, bytes[32]; } names[Max];

    bool allows(const uint8_t *p,unsigned n) const {
        if (!p || !n || n>32 || count>Max) return false;
        if (!count) return true;
        for (unsigned i=0;i<count;++i)
            if (names[i].n==n && !memcmp(names[i].bytes,p,n)) return true;
        return false;
    }

    bool same(const ScanTargets &other) const {
        if (count!=other.count || count>Max) return false;
        for (unsigned i=0;i<count;++i) {
            const auto &a=names[i], &b=other.names[i];
            if (a.n!=b.n || !a.n || a.n>32 || memcmp(a.bytes,b.bytes,a.n)) return false;
        }
        return true;
    }

    static bool decode(const void *raw,size_t size,const AirportWCL::ScanRequest &main,
                       ScanTargets &out) {
        if (!raw || size!=Bytes) return false;
        const auto p=static_cast<const uint8_t *>(raw);
        const unsigned total=AirportWCL::read32(p+Offset-4);
        if (total>Max || AirportWCL::read32(p+Bytes-4)) return false;
        ScanTargets next{};
        for (unsigned i=0;i<total;++i) {
            const auto entry=p+Offset+i*Width;
            const unsigned n=AirportWCL::read32(entry+4);
            // The last sixteen bytes are not required for an ordinary
            // name. Refuse additional constraints we cannot interpret.
            if (n>32 || AirportWCL::read32(entry)>1) return false;
            for (unsigned j=40;j<Width;++j) if (entry[j]) return false;
            if (!n) continue;
            auto &dst=next.names[next.count++];
            dst.n=uint8_t(n);
            memcpy(dst.bytes,entry+8,n);
        }
        // Do not guess whether a wildcard mixed with targets is a union.
        if (next.count && next.count!=total) return false;
        if (main.ssidLength && !next.allows(main.ssid,main.ssidLength)) return false;
        out=next;
        return true;
    }
};
}
