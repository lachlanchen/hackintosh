#!/bin/bash
# Build only the BigSurface core in a fresh directory. Never load or install it.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
cd "$root"
mkdir -p build
out=$(mktemp -d "$PWD/build/battery-trial.XXXXXX")
fetch() {
  local repo=$1 path=$2 tag=$3 pin=$4
  [[ -d $path/.git ]] || git -c advice.detachedHead=false clone -q --depth 1 --branch "$tag" "git@github.com:$repo.git" "$path"
  [[ $(git -C "$path" rev-parse HEAD) == "$pin" ]]
}
up=$PWD/build/battery-core-1.1
pin=3e55c388ff91b007f51d4d6085a1b3acbd447e28
if [[ ! -e $up/.git ]]; then
  git init -q "$up"
  git -C "$up" remote add origin git@github.com:Xiashangning/BigSurface.git
  git -C "$up" fetch -q --depth 1 origin "$pin"
  git -C "$up" checkout -q --detach "$pin"
fi
[[ $(git -C "$up" rev-parse HEAD) == "$pin" ]]
fetch acidanthera/Lilu build/battery-lilu-1.7.2 1.7.2 e4748cc081bf060302c7d3c44a643ce1d11b7e1d
fetch acidanthera/VirtualSMC build/battery-vsmc-1.3.8 1.3.8 b15991dd87e36a102bf159ea56490e3126245590
git -C "$up" -c url.git@github.com:.insteadOf=https://github.com/ submodule update --init --depth 1 MacKernelSDK Dependencies/VoodooGPIO Dependencies/VoodooSerial
git -C "$up" archive HEAD BigSurface | tar -x -C "$out"
git init -q "$out"
git -C "$out" apply --unidiff-zero "$root/battery/bigsurface-3e55c38.patch"
src="$out/BigSurface/BigSurface/SurfaceSerialHub"
cp battery/PackCapture.hpp battery/HubCapture.inc "$src/"
mkdir -p "$out/Dependencies"
ln -s "$up/MacKernelSDK" "$out/MacKernelSDK"
for name in VoodooGPIO VoodooSerial; do ln -s "$up/Dependencies/$name" "$out/Dependencies/$name"; done
for spec in 'Lilu Lilu/Headers' 'VirtualSMC VirtualSMCSDK'; do
  read -r name headers <<< "$spec"
  sdk="$out/Dependencies/$name.kext/Contents/Resources"
  mkdir -p "$sdk"
  if [[ $name == Lilu ]]; then base="$PWD/build/battery-lilu-1.7.2"; else base="$PWD/build/battery-vsmc-1.3.8"; fi
  ln -s "$base/$headers" "$sdk/${headers##*/}"
done
project="$out/BigSurface/BigSurface.xcodeproj"
# Only remove upstream's post-build phase that moves four unrelated plugin products.
plutil -convert xml1 "$project/project.pbxproj"
python3 - "$project/project.pbxproj" <<'PY'
import plistlib,sys
from pathlib import Path
p=Path(sys.argv[1]); d=plistlib.loads(p.read_bytes()); objects=d["objects"]
target,=[v for v in objects.values() if v.get("isa")=="PBXNativeTarget" and v["name"]=="BigSurface"]
phase,=[k for k in target["buildPhases"] if objects[k]["isa"]=="PBXShellScriptBuildPhase"]
assert "PlugIns/BigSurfaceHIDDriver.kext" in objects[phase]["shellScript"]
target["buildPhases"].remove(phase); p.write_bytes(plistlib.dumps(d))
PY
for test in capture hub; do
  xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
    -fno-sanitize-recover=all -fno-omit-frame-pointer -I"$src" \
    "tests/battery_${test}.cpp" -o "$out/test-$test"
  "$out/test-$test"
done
xcrun clang -std=c11 -Wall -Wextra -Werror battery/read_packs.c -framework IOKit \
  -framework CoreFoundation -o "$out/read-packs"
xcodebuild -jobs 1 -project "$project" -target BigSurface -configuration Release \
  SYMROOT="$out/products" OBJROOT="$out/objects" CODE_SIGNING_ALLOWED=NO build >"$out/build.log" 2>&1 || {
  rg 'error:|fatal error:' "$out/build.log" | head -12 >&2; exit 1;
}
core="$out/products/Release/BigSurface.kext"
strings "$core/Contents/MacOS/BigSurface" | rg -x 'OrchardReadPacks' >/dev/null
strings "$core/Contents/MacOS/BigSurface" | rg -x 'OrchardPackEvents' >/dev/null
echo "Built core only: $core (capture disabled unless explicitly enabled)."
