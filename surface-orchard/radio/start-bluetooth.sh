#!/bin/sh
# Prepended to the existing radio dispatch. No firmware operations here.
# Sequoia cannot select the internal 1286:204c USB function if both
# controller defaults are absent. Preserve any existing controller choice.
orchard_bluetooth_defaults() (
    export LC_ALL=C
    [ "$(/usr/sbin/sysctl -n kern.osversion)" = 24G720 ] || exit 0
    [ "$(/usr/sbin/sysctl -n hw.model)" = MacBookPro16,3 ] || exit 0
    tree=$(/usr/sbin/ioreg -a -r -d 1 -k 'orchard,native-wifi-trial') || exit 0
    field() {
        printf '%s' "$tree" | /usr/bin/plutil -extract "0.$1" raw -expect "$2" -o - - 2>/dev/null
    }
    # Exactly one marked PCI endpoint; plutil returns Data as base64.
    if printf '%s' "$tree" | /usr/bin/plutil -type 1 - >/dev/null 2>&1; then exit 0; fi
    [ "$(field IOObjectClass string)" = IOPCIDevice ] &&
        [ "$(field pcidebug string)" = 1:0:0 ] &&
        [ "$(field vendor-id data)" = 'qxEAAA==' ] &&
        [ "$(field device-id data)" = 'OCsAAA==' ] &&
        [ "$(field subsystem-vendor-id data)" = 'BwAAAA==' ] &&
        [ "$(field subsystem-id data)" = 'XgQAAA==' ] &&
        [ "$(field class-code data)" = 'AAACAA==' ] &&
        [ "$(field revision-id data)" = 'AAAAAA==' ] &&
        [ "$(field orchard,native-wifi-trial data)" = 'AQ==' ] || exit 0

    for key in bluetoothExternalDongleFailed bluetoothInternalControllerInfo; do
        # Read one key at a time; no dumps, no deletes. A read error is not absence.
        error=$(/usr/sbin/nvram "$key" 2>&1 >/dev/null) && exit 0
        [ "$error" = "nvram: Error getting variable - '$key': (iokit/common) data was not found" ] || exit 0
    done
    /usr/sbin/nvram 'bluetoothExternalDongleFailed=%00' \
        'bluetoothInternalControllerInfo=%00%00%00%00%00%00%00%00%00%00%00%00%00%00'
)

orchard_bluetooth_defaults || echo 'Bluetooth selection deferred; continuing normal startup' >&2
# The independent driver owns its one firmware transfer. Do not dispatch
# the historical user-space upload if it has already published a port.
if /usr/sbin/ioreg -r -d1 -k 'orchard,independent-station' 2>/dev/null | /usr/bin/grep -q '<class IOPCIDevice,'; then
    exit 0
fi
