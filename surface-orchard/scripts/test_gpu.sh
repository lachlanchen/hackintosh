#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
if [[ $# -ne 0 ]]; then
  if [[ $# -ne 2 || $1 != --fit ]]; then
    echo "usage: $0 [--fit DATA.json]" >&2; exit 2
  fi
  mkdir -p "$root/build"
  tmp=$(mktemp -d "$root/build/metal-fit.XXXXXXXX")
  trap 'rm -f "$tmp/probe"; rmdir "$tmp"' EXIT
  xcrun swiftc -O "$root/gpu/MetalTrainingProbe.swift" -o "$tmp/probe"
  mv "$tmp/probe" "$root/build/metal-training-probe"
  python3 -Es "$root/tools/graphics_health.py" >&2
  "$root/build/metal-training-probe" --fit "$2"
  exit
fi
mkdir -p "$root/build" "$root/results"
xcrun swiftc -O -framework Metal -framework MetalPerformanceShaders \
  -framework MetalPerformanceShadersGraph "$root/gpu/MetalTrainingProbe.swift" \
  -o "$root/build/metal-training-probe" > "$root/results/metal-build.log" 2>&1
python3 -Es "$root/tools/graphics_health.py" >&2
"$root/build/metal-training-probe" > "$root/results/metal-training.json" \
  2> "$root/results/metal-training.stderr.log"
cat "$root/results/metal-training.json"
