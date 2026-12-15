// SPDX-License-Identifier: GPL-2.0-only
#include <cassert>
#include <cstdio>
#include <cstring>
#include "StationScratch.hpp"
extern "C" {
#include "mlan.h"
}

int main() {
    mlan_ds_bss reference{}, candidate{};
    for (unsigned value=0;value<256;++value) {
        for (unsigned start=0;start<=1;++start) {
            auto *bytes=reinterpret_cast<unsigned char *>(&reference);
            for (size_t i=0;i<sizeof(reference);++i)
                bytes[i]=static_cast<unsigned char>(value+i*77+(i>>7));
            std::memcpy(&candidate,&reference,sizeof(candidate));
            // The pinned driver's old phase-9 copy, clear, restore sequence.
            mlan_ssid_bssid saved{};
            if (start) saved=reference.param.ssid_bssid;
            std::memset(&reference,0,sizeof(reference));
            if (start) reference.param.ssid_bssid=saved;
            orchardResetBss(candidate,start);
            assert(!std::memcmp(&candidate,&reference,sizeof(reference)));
        }
    }
    std::printf("Peer scratch: 512 exact BSS transitions (%zu bytes, %zu-byte result).\n",
                sizeof(reference),sizeof(mlan_ssid_bssid));
}
