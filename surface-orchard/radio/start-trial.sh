#!/bin/sh
# Only for the hardware-tested, opt-in Marvell trial. Never load a kext.
set -eu
base='/Library/Application Support/SurfaceOrchard/Radio'
client="$base/marvell_fwupload"
if [ "$(/usr/bin/sw_vers -buildVersion)" != 24G720 ]; then
    echo 'Untested macOS build; skip automatic firmware startup'
    exit 0
fi
if ! /usr/sbin/ioreg -r -d1 -c MarvellW8897Controller | /usr/bin/grep -q '<class MarvellW8897Controller'; then
    exit 0
fi
if ! /usr/bin/kmutil showloaded --list-only 2>/dev/null | /usr/bin/awk '
    $6=="brainworks.driver.MarvellW8897" && $8=="8C830D72-379C-3812-9B3A-9B0B2D24F733" {ok=1}
    END {exit !ok}'; then
    echo 'Driver build not recognized; no hardware request' >&2
    exit 1
fi
case $("$client" --status) in
    registered=1*) echo 'Core already registered; no hardware request'; exit 0 ;;
    registered=0*) exec "$client" --start-core "$base/pcie8897_uapsta.bin" ;;
    *) echo 'Unexpected driver status; no hardware request' >&2; exit 1 ;;
esac
