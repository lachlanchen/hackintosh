// SPDX-License-Identifier: GPL-2.0-only
#pragma once

// The host sees Ethernet + IPv6. Only the secondary BSS carries the
// extra 16 bytes. Receiving a larger frame never licenses a larger TX.
enum {
    OrchardPeerHeader=16,
    OrchardOutMin=14+40,
    OrchardOutMax=1514-OrchardPeerHeader,
#ifdef ORCHARD_PEER_FULL_RX
    OrchardInMax=14+1500,
#else
    OrchardInMax=OrchardOutMax,
#endif
    OrchardInWireMax=OrchardInMax+OrchardPeerHeader,
    OrchardInPayloadMax=OrchardInMax-OrchardOutMin
};
