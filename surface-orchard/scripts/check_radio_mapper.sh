#!/bin/bash
# Host checks, optionally link an offline bundle. Never opens a controller.
set -euo pipefail
if (( $# > 2 )) || [[ $# -ge 1 && $1 != --bundle ]] || [[ $# == 2 && $2 != --inventory ]]; then
    echo "Usage: $0 [--bundle [--inventory]]" >&2
    exit 2
fi
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
sdk=$(xcrun --sdk macosx --show-sdk-path)
[[ $(xcrun --sdk macosx --show-sdk-version) == 15.2 ]]
mkdir -p build
out=$(mktemp -d "$PWD/build/radio-mapper.XXXXXXXX")
opts=(-std=c++17 -Wall -Wextra -Werror)
xcrun clang++ "${opts[@]}" -fsanitize=address,undefined -fno-sanitize-recover=all -O1 \
    tests/radio_mapper.cpp -o "$out/host"
"$out/host"
mkdir -p "$out/mock/IOKit/pci" "$out/mock/mach"
for header in IOKit/{IOBufferMemoryDescriptor,IODMACommand,IOMapper,pci/IOPCIDevice}.h mach/task.h; do
    ln -s "$PWD/tests/radio_mapper_fixture.hpp" "$out/mock/$header"
done
xcrun clang++ "${opts[@]}" -fsanitize=address,undefined -fno-sanitize-recover=all -O1 \
    -I"$out/mock" tests/radio_mapper_adapter.cpp radio/mapper/RadioMapper.cpp -o "$out/adapter"
"$out/adapter"
xcrun clang++ "${opts[@]}" -fsanitize=address,undefined -fno-sanitize-recover=all -O1 \
    -I"$out/mock" -DORCHARD_DOMAIN_LEASE tests/radio_mapper_adapter.cpp radio/mapper/RadioMapper.cpp -o "$out/leased"
"$out/leased"
target=(-target x86_64-apple-macos15.2 -isysroot "$sdk")
kernel=("${target[@]}" -mkernel -Os -DKERNEL -nostdinc
    -isystem "$sdk/System/Library/Frameworks/Kernel.framework/Headers"
    -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -fno-builtin -fno-common)
cpp=("${opts[@]}" "${kernel[@]}" -fno-rtti -fno-exceptions -fapple-kext
    -Wframe-larger-than=2048 -Wno-deprecated-declarations)
xcrun clang++ "${cpp[@]}" -c radio/mapper/RadioMapper.cpp -o "$out/RadioMapper.o"
file "$out/RadioMapper.o"
[[ ${1:-} == --bundle ]] || exit 0
objc=(-fobjc-arc -Wall -Wextra -Werror -O2 -Wl,-reproducible -framework Foundation)
xcrun clang "${objc[@]}" tests/radio_report.m -o "$out/radio-report"
"$out/radio-report"
if [[ ${2:-} == --inventory ]]; then
    objc+=(-DORCHARD_INVENTORY_ONLY)
fi
xcrun clang "${objc[@]}" -DORCHARD_CAPACITY_ONLY tests/gp106_report.m -o "$out/gpu-report"
"$out/gpu-report"
xcrun clang "${objc[@]}" -DORCHARD_CAPACITY_ONLY -fsanitize=address,undefined \
    -fno-sanitize-recover=all tests/radio_action.m -o "$out/radio-action"
"$out/radio-action"
xcrun clang "${objc[@]}" -framework IOKit -framework CoreGraphics -framework SystemConfiguration \
    radio/mapper/request_radio.m -o "$out/request-radio-map"
name=OrchardRadioQualification
bundle="$out/$name.kext/Contents"
mkdir -p "$bundle/MacOS"
xcrun clang "${kernel[@]}" -c radio/mapper/Module.c -o "$out/module.o"
xcrun clang++ "${cpp[@]}" -c "radio/mapper/$name.cpp" -o "$out/owner.o"
xcrun clang++ "${target[@]}" -nostdlib -Wl,-kext -Wl,-reproducible \
    "$out/module.o" "$out/owner.o" "$out/RadioMapper.o" -lkmodc++ -lkmod -lcc_kext \
    -o "$bundle/MacOS/$name"
cp radio/mapper/Qualification.plist "$bundle/Info.plist"
plutil -lint "$bundle/Info.plist"
file "$bundle/MacOS/$name"
printf 'Offline host mapping bundle: %s. Not installed or loaded.\n' "${bundle%/Contents}"
