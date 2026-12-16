#!/bin/bash
# Build only. The no-argument helper is observational and never opens a device.
set -euo pipefail
[[ $# == 0 ]] || exit 2
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
[[ $(xcrun --sdk macosx --show-sdk-version) == 15.2 ]]
mkdir -p build
out=$(mktemp -d "$PWD/build/fusion.XXXXXXXX")
xcrun clang -Wall -Wextra -Werror -std=c11 tests/fusion_absence.c -framework IOKit -o "$out/test-absence"
"$out/test-absence"
flags=(-arch x86_64 -fobjc-arc -O2 -Wall -Wextra -Werror -Wl,-reproducible
       -framework Foundation -framework CoreGraphics -framework SystemConfiguration -framework IOKit)
xcrun clang "${flags[@]}" fusion/request_trial.m -o "$out/request-trial"
xcrun clang "${flags[@]}" -DORCHARD_STATION_VIDEO fusion/request_trial.m -o "$out/request-color"
xcrun clang "${flags[@]}" -DORCHARD_FUSION radio/clock/request_clock.m -o "$out/request-clock"
xcrun clang "${flags[@]}" -DORCHARD_READ_ONLY_DIAGNOSTICS fusion/request_trial.m -o "$out/diagnose"
shasum -a 256 "$out/request-trial" "$out/request-clock" "$out/diagnose" "$out/request-color"
