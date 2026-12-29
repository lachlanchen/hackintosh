#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
mkdir -p build
stage=$(mktemp -d "$PWD/build/host-bluetooth.XXXXXXXX")
flags=(-swift-version 5 -O -warnings-as-errors -target x86_64-apple-macos15.0 -framework IOKit)
sources=(menu/StationCatalog.swift radio/HostBluetooth.swift radio/BootBluetooth.swift)
if [[ $# == 1 && "$1" == daily-host ]]; then
    mkdir "$stage/radio"
    cp radio/BootBluetooth.swift "$stage/radio"
    /usr/bin/patch -d "$stage" -F 0 -p1 -i "$PWD/trials/daily-bluetooth.patch" >&2
    sources=(menu/StationCatalog.swift radio/HostBluetooth.swift "$stage/radio/BootBluetooth.swift" radio/StationOwner.swift radio/DailyBluetooth.swift)
    xcrun swiftc "${flags[@]}" radio/StationOwner.swift radio/DailyBluetooth.swift tests/daily_bluetooth.swift -o "$stage/check-daily"
    "$stage/check-daily" >&2
elif [[ $# != 0 ]]; then
    exit 2
fi
xcrun swiftc "${flags[@]}" "${sources[@]}" -D HOST_BLUETOOTH_TEST tests/host_bluetooth.swift -o "$stage/check"
"$stage/check" >&2
for build in first second; do
    mkdir "$stage/$build"
    helper="$stage/$build/boot-bluetooth"
    xcrun swiftc "${flags[@]}" "${sources[@]}" -o "$helper"
    codesign --sign - --identifier art.lazying.surface-orchard.boot-bluetooth "$helper"
    codesign --verify --strict "$helper"
done
cmp "$stage/first/boot-bluetooth" "$stage/second/boot-bluetooth"
shasum -a 256 "$helper"
