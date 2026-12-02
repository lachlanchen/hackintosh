#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
mkdir -p "$root/build" "$root/results"
xcrun swiftc -O -framework Metal -framework MetalPerformanceShaders \
  -framework MetalPerformanceShadersGraph "$root/gpu/MetalTrainingProbe.swift" \
  -o "$root/build/metal-training-probe" > "$root/results/metal-build.log" 2>&1
"$root/build/metal-training-probe" > "$root/results/metal-training.json" \
  2> "$root/results/metal-training.stderr.log"
cat "$root/results/metal-training.json"
