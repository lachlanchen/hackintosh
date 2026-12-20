#!/bin/bash
# Compile only. Never request a firmware operation during a build.
set -euo pipefail
name=request-policy
flags=(-Wall -Wextra -Werror)
if [[ $# != 0 ]]; then
    [[ $# == 1 && $1 == --sample ]] || exit 2
    name=request-station-time
    flags+=(-DORCHARD_STATION_SAMPLE)
fi
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
[[ $(xcrun --sdk macosx --show-sdk-version) == 15.2 ]]
mkdir -p build
out=$(mktemp -d "$PWD/build/peer-helper.XXXXXXXX")
xcrun clang "${flags[@]}" -O2 -fobjc-arc -framework Foundation -framework IOKit \
    -framework CoreGraphics -framework SystemConfiguration -Wl,-reproducible \
    radio/peer/request_policy.m -o "$out/$name"
printf 'Built %s/%s. No firmware request.\n' "$out" "$name"
