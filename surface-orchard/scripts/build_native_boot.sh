#!/bin/sh
# Build and test one local policy. No installation or startup.
set -eu
mode=${1:-usb}
case "$mode" in
    usb) name=native-boot; set -- ;;
    early-usb) name=native-boot; set -- -DORCHARD_EARLY -DORCHARD_EARLY_USB radio/EarlyStation.swift ;;
    normal) name=normal-boot; set -- -DORCHARD_NORMAL ;;
    early) name=normal-boot; set -- -DORCHARD_NORMAL -DORCHARD_EARLY radio/EarlyStation.swift ;;
    *) exit 2 ;;
esac
cd "$(dirname "$0")/.."
mkdir -p build
tmp=$(/usr/bin/mktemp -d "$PWD/build/native.XXXXXXXX")
src=radio
if [ "$mode" != usb ]; then
    src="$tmp/radio"
    mkdir "$src"
    cp radio/StationBoot.swift radio/NativeBoot.swift "$src"
    /usr/bin/patch -d "$tmp" -F 0 -p1 -i "$PWD/trials/normal-start.patch"
    if [ "$mode" = early ] || [ "$mode" = early-usb ]; then
        /usr/bin/patch -d "$tmp" -F 0 -p1 -i "$PWD/trials/early-start.patch"
    fi
    if [ "$mode" = early-usb ]; then
        # Reuse the early lifecycle, but keep the USB marker and USB hardware requirements.
        cp radio/StationBoot.swift "$src"
        /usr/bin/patch -d "$tmp" -F 0 -p1 -i "$PWD/trials/early-usb.patch"
    fi
fi
/usr/bin/xcrun swiftc "$@" -warnings-as-errors -parse-as-library \
    "$src/StationBoot.swift" tests/station_boot.swift -o "$tmp/test-boot"
"$tmp/test-boot"
/usr/bin/xcrun swiftc "$@" -O -warnings-as-errors -parse-as-library \
    "$src/StationBoot.swift" "$src/NativeBoot.swift" -o "$tmp/$name"
/usr/bin/codesign --sign - --identifier "art.lazying.surface-orchard.$name" \
    --timestamp=none --options runtime "$tmp/$name"
/usr/bin/codesign --verify --strict "$tmp/$name"
/usr/bin/shasum -a 256 "$tmp/$name"
