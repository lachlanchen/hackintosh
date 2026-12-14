#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
mkdir -p build
xcrun swiftc -swift-version 5 -O menu/*.swift -framework AppKit -framework IOKit \
  -framework CoreBluetooth -framework IOBluetooth -framework CoreWLAN -framework Security -Xlinker -sectcreate -Xlinker __TEXT \
  -Xlinker __info_plist -Xlinker menu/Info.plist -o build/OrchardWiFi
codesign --force -s - --identifier art.lazying.surface-orchard.wifi-menu build/OrchardWiFi
