#!/bin/bash
# Verify a disposable controller object, never a bootable or installed kext.
set -euo pipefail
src=$(cd "${1:?existing native-board-audit build directory}" && pwd -P)
cd "$(dirname "$0")/.."
root=$PWD
mkdir -p build
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
PYTHONPATH=tools /usr/bin/python3 -B -c '
from check_peer_build import host_sources
from peer_board import HOSTS
from pathlib import Path
import sys
if HOSTS.get(host_sources(Path(sys.argv[1])))!="audit":
    raise SystemExit("Expected the original audited station sources")
' "$src"
tmp=$(mktemp -d "$root/build/handoff.XXXXXXXX")
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
  -fno-sanitize-recover=all tests/fusion_phase.cpp -o "$tmp/phase"
"$tmp/phase"
cd "$tmp"
mkdir -p Contents/MacOS orchard
cp "$src"/orchard/*.{inc,hpp} orchard/
cp "$src"/orchard/{BootLimits,PmuReport,EngineReport}.h orchard/
cp "$root/radio/fusion/RadioPhase.hpp" orchard/
unit=Contents/MacOS/MarvellW8897Controller.cpp
cp "$src/$unit" "$unit"
/usr/bin/patch -F 0 -p1 < "$root/trials/native-handoff.patch"
xcrun clang++ -target x86_64-apple-macos15.4 -mkernel -std=gnu++20 -nostdinc \
  -fno-exceptions -fno-rtti -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
  -fapple-kext -fasm-blocks -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -Os \
  -DORCHARD_DOMAIN_LEASE -DORCHARD_HOST_SURVEY -DORCHARD_BOOT_LIMITS -DORCHARD_PMU_WINDOW \
  -DWIFI_DIRECT_SUPPORT -DORCHARD_ROLE_SURVEY -Wframe-larger-than=2048 \
  -Wno-deprecated-anon-enum-enum-conversion -Wno-inconsistent-missing-override \
  -isystem "$src/MacKernelSDK/Headers" -isystem "$src/wcl/include" \
  -isystem "$src/wcl/include/Airport" -isystem "$src/wcl/AirportItlwm" \
  -isystem "$src/wcl/include/Airport/macOS15" -isystem "$src/nxp-mwifiex/mlan" \
  -Iorchard -I"$src/Contents/MacOS" -I"$src/orchard" -c "$unit" -o handoff.o
file "$tmp/handoff.o"
