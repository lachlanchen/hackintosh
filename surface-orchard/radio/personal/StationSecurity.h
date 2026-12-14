// SPDX-License-Identifier: GPL-2.0-only
#pragma once
// Check both before closing the port and at the actual command builder.
// With EWPA alone the vendor code would copy both advertised IEs. Require
// the explicit phase-7 RSN override, never a fallback to that branch.
static inline int orchard_station_security(mlan_private *priv, const BSSDescriptor_t *bss)
{
    static const t_u8 rsn[] = {
        48,20, 1,0, 0,15,172,4, 1,0, 0,15,172,4, 1,0, 0,15,172,2, 0,0
    };
    if (!priv || !bss || priv->wps.session_enable || priv->sec_info.wpa_enabled ||
        priv->sec_info.authentication_mode != MLAN_AUTH_MODE_OPEN)
        return 0;
    if (!bss->cap_info.privacy)
        return !bss->prsn_ie && !bss->pwpa_ie && !priv->wpa_ie_len &&
               !priv->sec_info.ewpa_enabled && !priv->sec_info.wpa2_enabled &&
               priv->sec_info.encryption_mode == MLAN_ENCRYPTION_MODE_NONE;
    return bss->prsn_ie && priv->sec_info.wpa2_enabled && priv->sec_info.ewpa_enabled &&
           priv->sec_info.encryption_mode == MLAN_ENCRYPTION_MODE_CCMP &&
           priv->wpa_ie_len == sizeof(rsn) &&
           !memcmp(priv->adapter, priv->wpa_ie, rsn, sizeof(rsn));
}
