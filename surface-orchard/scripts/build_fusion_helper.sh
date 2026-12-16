#!/bin/bash
# Build only. The no-argument helper is observational and never opens a device.
set -euo pipefail
[[ $# == 0 ]] || exit 2
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
[[ $(xcrun --sdk macosx --show-sdk-version) == 15.2 ]]
mkdir -p build
out=$(mktemp -d "$PWD/build/fusion.XXXXXXXX")
xcrun clang -arch x86_64 -fobjc-arc -O2 -Wall -Wextra -Werror -Wl,-reproducible \
    -framework Foundation -framework CoreGraphics -framework SystemConfiguration -framework IOKit \
    fusion/request_trial.m -o "$out/request-trial"
shasum -a 256 "$out/request-trial"
