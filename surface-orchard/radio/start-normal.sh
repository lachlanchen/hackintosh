#!/bin/sh
# Normal startup is separate from the native.cfg rehearsal and unmarked boots.
if /usr/sbin/ioreg -r -d1 -k 'orchard,normal-station' 2>/dev/null | /usr/bin/grep -q '<class IOPCIDevice,'; then
    exec '/Library/Application Support/SurfaceOrchard/Radio/normal-boot' --boot
fi
