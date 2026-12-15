#!/bin/bash
# Host checks and an unlinked kernel object. Never opens a controller.
set -euo pipefail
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
xcrun clang++ "${opts[@]}" -target x86_64-apple-macos15.2 -isysroot "$sdk" -mkernel -Os \
    -DKERNEL -nostdinc -isystem "$sdk/System/Library/Frameworks/Kernel.framework/Headers" \
    -fno-rtti -fno-exceptions -fapple-kext -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
    -Wframe-larger-than=2048 -Wno-deprecated-declarations -fno-builtin -fno-common \
    -c radio/mapper/RadioMapper.cpp -o "$out/RadioMapper.o"
file "$out/RadioMapper.o"
