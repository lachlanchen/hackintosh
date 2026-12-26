#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
mkdir -p build
stage=$(mktemp -d "$PWD/build/hotspot.XXXXXXXX")
flags=(-swift-version 5 -warnings-as-errors -target x86_64-apple-macos15.0)
xcrun swiftc "${flags[@]}" -D HOTSPOT_TEST hotspot/Station.swift hotspot/main.swift tests/hotspot.swift -o "$stage/check"
"$stage/check" >&2
app="$stage/Orchard Hotspot.app"
mkdir -p "$app/Contents/MacOS"
cp hotspot/Info.plist "$app/Contents/"
xcrun swiftc "${flags[@]}" hotspot/Station.swift hotspot/main.swift -o "$app/Contents/MacOS/OrchardHotspot"
codesign --force --sign - --options runtime "$app"
codesign --verify --strict "$app"
printf '%s\n' "$app"
