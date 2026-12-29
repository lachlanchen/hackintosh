#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
mkdir -p build
stage=$(mktemp -d "$PWD/build/host-bluetooth.XXXXXXXX")
flags=(-swift-version 5 -O -warnings-as-errors -target x86_64-apple-macos15.0 -framework IOKit)
sources=(radio/HostBluetooth.swift radio/BootBluetooth.swift)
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
