// SPDX-License-Identifier: GPL-2.0-only
#pragma once

/* A station's primary is not a dwell target. The extra primary belongs
 * only to the separate same-channel build, not to the social sweep. */
#if defined(ORCHARD_HOME_36) && !defined(ORCHARD_PEER_FIXTURE) && \
    !(defined(ORCHARD_PEER_DEVICE) && defined(ORCHARD_CHANNEL_MAP))
#error "Home 36 requires the isolated mapped peer build"
#endif

static inline __attribute__((always_inline)) int orchard_home_lower(unsigned ch)
{
#ifdef ORCHARD_HOME_36
    return ch==44 || ch==36;
#else
    return ch==44;
#endif
}

static inline __attribute__((always_inline)) int orchard_home_primary(unsigned ch)
{
    return ch==6 || orchard_home_lower(ch) || ch==149;
}
