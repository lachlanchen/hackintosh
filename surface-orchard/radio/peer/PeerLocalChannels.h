// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerHome.h"
#include "PeerRequest.h"

static inline unsigned orchard_local_word(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1]<<8) | ((unsigned)p[2]<<16) | ((unsigned)p[3]<<24);
}

/* The 24G720 request is not an over-the-air sequence. Its 400 bytes
 * contain up to 32 native channels, not 128 packed three-byte entries.
 * A 20 MHz infrastructure entry in either reviewed 5 GHz group can
 * explain a gap. Never count such an entry as a social channel or
 * as permission to leave the station channel. */
static inline int orchard_local_active_mask(const unsigned char *request,unsigned size,unsigned char home,unsigned short *out)
{
    if (!request || size!=OrchardActiveSequenceBytes || !out || !orchard_home_primary(home) ||
        orchard_local_word(request)!=1 ||
        request[4] || request[5]!=16 || request[6]!=3 || request[7]!=3 ||
        request[8] || request[9]!=255 || request[10] || request[11]) return 0;
    unsigned short mask=0;
    for (unsigned i=0;i<16;++i) {
        const unsigned char *entry=request+12+12*i;
        const unsigned channel=orchard_local_word(entry+4),flags=orchard_local_word(entry+8);
        const int five=(channel>=36 && channel<=48 && !(channel%4)) ||
                       (channel>=149 && channel<=161 && !((channel-149)%4));
        if (orchard_local_word(entry)!=1 ||
            (channel!=6 && !five) ||
            (flags&~0x80u)!=(channel==6 ? 0xau : 0x12u)) return 0;
        if (channel==home) mask|=(unsigned short)(1u<<i);
    }
    if (!mask) return 0;
    *out=mask;
    return 1;
}

static inline int orchard_local_mask(const unsigned char *request,unsigned size,unsigned char home,unsigned short *out)
{
    return size==OrchardSequenceBytes &&
        orchard_local_active_mask(request,OrchardActiveSequenceBytes,home,out);
}
