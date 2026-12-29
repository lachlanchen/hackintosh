#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
mkdir -p build
stage=$(mktemp -d "$PWD/build/hotspot.XXXXXXXX")
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -target x86_64-apple-macos15.0 \
    -c hotspot/Personal.cpp -o "$stage/Personal.o"
flags=(-swift-version 5 -warnings-as-errors -target x86_64-apple-macos15.0
       -import-objc-header hotspot/Personal.h "$stage/Personal.o")
xcrun swiftc "${flags[@]}" -D HOTSPOT_TEST menu/StationCatalog.swift hotspot/Station.swift hotspot/main.swift tests/hotspot.swift -o "$stage/check"
"$stage/check" >&2
app="$stage/Orchard Hotspot.app"
mkdir -p "$app/Contents/MacOS"
cp hotspot/Info.plist "$app/Contents/"
xcrun swiftc "${flags[@]}" menu/StationCatalog.swift hotspot/Station.swift hotspot/main.swift -o "$app/Contents/MacOS/OrchardHotspot"
codesign --force --sign - --options runtime "$app"
codesign --verify --strict "$app"
printf '%s\n' "$app"
