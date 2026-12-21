#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
mkdir -p build
xcrun clang++ -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations \
  gpu/sgemm.cpp tests/sgemm_gpu_test.cpp -framework OpenCL -o build/sgemm-test
python3 -Es tools/graphics_health.py >&2
exec build/sgemm-test "$@"
