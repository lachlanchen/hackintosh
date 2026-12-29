#!/bin/bash
# Exercise and reproduce the pre-login helper without running the power path.
set -euo pipefail
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
mkdir -p build
stage=$(mktemp -d "$PWD/build/boot-power.XXXXXXXX")
flags=(-swift-version 5 -O -warnings-as-errors -framework IOKit -framework CoreWLAN)
sources=(menu/StationCatalog.swift menu/StationLink.swift menu/AutoJoin.swift menu/NativePower.swift radio/BootPower.swift)
xcrun swiftc "${flags[@]}" "${sources[@]}" -D BOOT_POWER_TEST tests/boot_power.swift -o "$stage/check"
"$stage/check"
for build in first second; do
    mkdir "$stage/$build"
    helper="$stage/$build/boot-power"
    xcrun swiftc "${flags[@]}" "${sources[@]}" -o "$helper"
    codesign --sign - --identifier art.lazying.surface-orchard.boot-power "$helper"
    codesign --verify --strict "$helper"
done
cmp "$stage/first/boot-power" "$stage/second/boot-power"
shasum -a 256 "$helper"
