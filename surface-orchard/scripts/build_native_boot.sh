#!/bin/sh
# Build and test the local USB trial helper only. No installation or startup.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
tmp=$(/usr/bin/mktemp -d "$PWD/build/native.XXXXXXXX")
/usr/bin/xcrun swiftc -warnings-as-errors -parse-as-library \
    radio/StationBoot.swift tests/station_boot.swift -o "$tmp/test-boot"
"$tmp/test-boot"
/usr/bin/xcrun swiftc -O -warnings-as-errors -parse-as-library \
    radio/StationBoot.swift radio/NativeBoot.swift -o "$tmp/native-boot"
/usr/bin/codesign --sign - --identifier art.lazying.surface-orchard.native-boot \
    --timestamp=none --options runtime "$tmp/native-boot"
/usr/bin/codesign --verify --strict "$tmp/native-boot"
/usr/bin/shasum -a 256 "$tmp/native-boot"
