#!/bin/bash
# Build only. Never installs, loads a kext, or writes an EFI partition.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
upstream="$root/external/MarvellW8897"
revision=18c4ea50b2f759e08668e491bc1dc0b44eb89007
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
results="$root/results"
case "${1:-baseline}" in
  baseline) ;;
  scan-list) results="$results/scan-list" ;;
  *) echo "Usage: $0 [baseline|scan-list]" >&2; exit 2 ;;
esac
mkdir -p "$root/build" "$results"
if [[ $(git -C "$upstream" rev-parse HEAD) != "$revision" ]]; then
  echo "Unexpected upstream revision; review patches before updating." >&2
  exit 1
fi

# Archive tracked sources into a fresh directory; leave upstream and local edits alone.
source=$(mktemp -d "$root/build/marvell.XXXXXX")
git -C "$upstream" archive "$revision" | tar -x -C "$source"
for dependency in MacKernelSDK nxp-mwifiex; do
  commit=$(git -C "$upstream" rev-parse "$revision:$dependency")
  mkdir -p "$source/$dependency"
  git -C "$upstream/$dependency" archive "$commit" | tar -x -C "$source/$dependency"
done
cd "$source"
for patch in "$root"/patches/*.patch; do
  /usr/bin/patch -p1 < "$patch"
done
if [[ ${1:-baseline} == scan-list ]]; then
  /usr/bin/patch -p1 < "$root/trials/scan-list.patch"
fi
xcodebuild -project MarvellW8897.xcodeproj -scheme MarvellW8897Kext \
  -configuration Release -derivedDataPath build/xcode CODE_SIGNING_ALLOWED=NO build \
  > "$results/marvell-reproducible-build.log" 2>&1
xcrun clang++ -std=c++17 -Wall -Wextra tests/firmware_protocol_test.cpp \
  Contents/MacOS/MarvellW8897FirmwareProtocol.cpp -o build/firmware_protocol_test
./build/firmware_protocol_test firmware/pcie8897_uapsta.bin \
  | tee "$results/firmware-protocol-test.log"
xcrun clang++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined \
  -I Contents/MacOS "$root/tests/firmware_fault_test.cpp" \
  Contents/MacOS/MarvellW8897FirmwareProtocol.cpp -o build/firmware_fault_test
./build/firmware_fault_test | tee "$results/firmware-fault-test.log"
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I Contents/MacOS "$root/tests/firmware_input_test.cpp" -o build/firmware_input_test
./build/firmware_input_test
for client in marvell_probe marvell_fwupload; do
  xcrun clang++ -std=c++17 -Wall -Wextra -framework IOKit -framework CoreFoundation \
    "local-test/$client.cpp" Contents/MacOS/MarvellW8897FirmwareProtocol.cpp \
    -o "build/$client"
done
if [[ ${1:-baseline} == scan-list ]]; then
  xcrun clang++ -std=c++17 -Wall -Wextra -Werror -I Contents/MacOS \
    -framework IOKit -framework CoreFoundation "$root/menu/scan_reader.cpp" -o build/orchard_scan_reader
fi
python3 "$root/tools/verify_marvell_build.py" "$source" \
  > "$results/marvell-build-verification.json"
cat "$results/marvell-build-verification.json"
printf '\nBuild directory: %s\nNo driver was installed or loaded.\n' "$source"
