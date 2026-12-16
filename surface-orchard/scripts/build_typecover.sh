#!/bin/bash
# Build only: no EFI writes, kext loading or replacement of the installed HID stack.
set -euo pipefail
case "$#:${1:-}" in
    0:) compare=0 ;;
    1:--compare) compare=1 ;;
    *) echo "Usage: $0 [--compare]" >&2; exit 2 ;;
esac
root=$(cd "$(dirname "$0")/.." && pwd)
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
mkdir -p "$root/build"
work=$(mktemp -d "$root/build/typecover.XXXXXX")
mkdir -p "$work/Dependencies"
fetch() {
  local name=$1 rev=$2 dest="$work/Dependencies/$1"
  git init -q "$dest"
  local origin="https://github.com/Xiashangning/$name.git"
  if [[ -n ${ORCHARD_TYPECOVER_SOURCE:-} ]]; then
    # Reuse only committed objects, never a previously patched working tree.
    origin=$(cd "$ORCHARD_TYPECOVER_SOURCE/$name" && pwd -P)
    [[ -d "$origin/.git" && $(git -C "$origin" rev-parse HEAD) == "$rev" ]]
  fi
  git -C "$dest" fetch -q --depth=1 "$origin" "$rev"
  git -C "$dest" -c advice.detachedHead=false checkout -q --detach FETCH_HEAD
  [[ $(git -C "$dest" rev-parse HEAD) == "$rev" ]]
}
fetch BigSurfaceHIDDriver f1aab181c3050602780a7ef34b3a123928a4d53f
fetch VoodooInput 6ce7ef35b3d2161733552377abcdbe7d84834c27
fetch VoodooSerial 71e459e2dae79593808dc968f7e4c8e5bbb56163
fetch VoodooGPIO d9bf9fdd15c32004c21df6090cc58e868b279dab
fetch BigSurface 82826312a429ede6e6f8441d49de2e2096b69ae4
cp -R "$work/Dependencies/BigSurface/BigSurface" "$work/BigSurface"
sdk="$root/external/MarvellW8897/MacKernelSDK"
sdk_rev=3f750085caa17ec3a7880f11c11bf4f48cd6a164
[[ $(git -C "$sdk" rev-parse HEAD) == "$sdk_rev" ]]
git init -q "$work/MacKernelSDK"
git -C "$sdk" archive "$sdk_rev" Headers Library | tar -xf - -C "$work/MacKernelSDK"
git -C "$work/MacKernelSDK" apply "$root/trackpad/hid-property.patch"
src="$work/Dependencies/BigSurfaceHIDDriver"
ln -s "$work/Dependencies" "$src/BigSurfaceHIDDriver/Dependencies"
compile() {
  local dest=$1
  mkdir -p "$dest"
  # Keep all legacy virtual slots except the IOHIDDevice property override
  # present in the working SB2 plugin. Never edit the shared SDK.
  xcodebuild -jobs 2 -project "$src/BigSurfaceHIDDriver.xcodeproj" -target BigSurfaceHIDDriver \
    -configuration Release SYMROOT="$dest/products" OBJROOT="$dest/objects" \
    'GCC_PREPROCESSOR_DEFINITIONS=$(inherited) ORCHARD_SB2_HID=1' \
    GCC_GENERATE_DEBUGGING_SYMBOLS=NO DEBUG_INFORMATION_FORMAT= CODE_SIGNING_ALLOWED=NO \
    build > "$dest/build.log" 2>&1 || {
      grep 'error:' "$dest/build.log" | head -8 >&2; exit 1;
    }
}
if (( compare )); then
  compile "$work/original"
fi
git -C "$src" apply "$root/trackpad/typecover.patch"
cp "$root/trackpad/TypingGate.hpp" "$src/BigSurfaceHIDDriver/HIDEventDriver/"
python3 "$root/tools/replay_typecover.py" "$src/BigSurfaceHIDDriver/HIDEventDriver"
compile "$work"
printf 'Offline Type Cover candidate: %s/products/Release/BigSurfaceHIDDriver.kext\n' "$work"
