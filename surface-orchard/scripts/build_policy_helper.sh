#!/bin/bash
# Compile only. Never request a firmware operation during a build.
set -euo pipefail
[[ $# == 0 ]] || exit 2
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
[[ $(xcrun --sdk macosx --show-sdk-version) == 15.2 ]]
mkdir -p build
out=$(mktemp -d "$PWD/build/peer-helper.XXXXXXXX")
xcrun clang -Wall -Wextra -Werror -O2 -fobjc-arc -framework Foundation -framework IOKit \
    -framework CoreGraphics -framework SystemConfiguration -Wl,-reproducible \
    radio/peer/request_policy.m -o "$out/request-policy"
printf 'Built %s/request-policy. No firmware request.\n' "$out"
