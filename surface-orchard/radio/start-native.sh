#!/bin/sh
# Installer prepends this dispatch to the exact original start-trial.sh.
if /usr/sbin/ioreg -r -d1 -k 'orchard,station-start' 2>/dev/null | /usr/bin/grep -q '<class IOPCIDevice,'; then
    exec '/Library/Application Support/SurfaceOrchard/Radio/native-boot' --boot
fi
