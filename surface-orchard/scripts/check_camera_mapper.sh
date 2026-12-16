#!/bin/bash
# Compile the real layout producer and an isolated, non-capturing map check.
# No kext, driver activation, hardware access or persistent installation.
set -euo pipefail
[[ $# == 0 ]] || exit 2
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
sdk=$(xcrun --sdk macosx --show-sdk-path)
[[ $(xcrun --sdk macosx --show-sdk-version) == 15.2 ]]
mkdir -p build
out=$(mktemp -d "$PWD/build/camera-mapper.XXXXXXXX")
cp camera/core/oc_cio2.c "$out"
source_hash=$(shasum -a 256 "$out/oc_cio2.c" | cut -d' ' -f1)
[[ "$source_hash" == ff627acf8545ec9ab8694cd1202012a2815658550f02930aba131f57a3aafd50 ]]
/usr/bin/patch -F 0 -d "$out" -p1 -i "$PWD/trials/camera-mapper.patch"
options=(-Wall -Wextra -Werror -DORCHARD_FIXED_FRAME -DORCHARD_NATIVE_FIELD -DORCHARD_CAMERA_MAPS
    -Doc_dma_alloc=orchard_check_alloc -Doc_dma_free=orchard_check_free
    -Doc_cio2_setup=orchard_check_setup -Doc_cio2_release=orchard_check_release
    -Icamera/core -Icamera/include -Icamera/mapper)
kernel=("${options[@]}" -target x86_64-apple-macos15.2 -isysroot "$sdk"
    -mkernel -Os -DKERNEL -nostdinc -Wframe-larger-than=2048
    -isystem "$sdk/System/Library/Frameworks/Kernel.framework/Headers"
    -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -fno-builtin -fno-common)
xcrun clang "${kernel[@]}" -std=c11 -c "$out/oc_cio2.c" -o "$out/Layout.o"
xcrun clang++ "${kernel[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext \
    -Wno-deprecated-declarations -c camera/mapper/CameraMapper.cpp -o "$out/CameraMapper.o"
file "$out/CameraMapper.o"
# Pin both sides of the C bridge and every direct kernel import on SDK 15.2.
symbols=$(xcrun nm -gjU "$out/Layout.o" | LC_ALL=C sort)
[[ "$symbols" == '_orchard_check_release
_orchard_check_setup' ]] || {
    echo "Unexpected Layout exports" >&2
    exit 1
}
symbols=$(xcrun nm -uj "$out/Layout.o" | LC_ALL=C sort)
[[ "$symbols" == '___bzero
_orchard_check_alloc
_orchard_check_free
_printf' ]] || {
    echo "Unexpected Layout imports" >&2
    exit 1
}
symbols=$(xcrun nm -gjU "$out/CameraMapper.o" | LC_ALL=C sort)
[[ "$symbols" == '__ZN7orchard4cio29checkMapsER11IOPCIDeviceR9IOServiceRKy
_orchard_check_alloc
_orchard_check_free' ]] || {
    echo "Unexpected CameraMapper exports" >&2
    exit 1
}
symbols=$(xcrun nm -uj "$out/CameraMapper.o" | LC_ALL=C sort)
[[ "$symbols" == '_IOFree
_IOMalloc
__ZN11IOPCIDevice19extendedConfigRead8Ey
__ZN11IOPCIDevice20extendedConfigRead16Ey
__ZN11IOPCIDevice20extendedConfigRead32Ey
__ZN12IODMACommand12OutputHost64EPS_NS_9Segment64EPvj
__ZN12IODMACommand17withSpecificationEPFbPS_NS_9Segment64EPvjEhyNS_14MappingOptionsEyjP8IOMapperS2_
__ZN15IORegistryEntry18getRegistryEntryIDEv
__ZN15OSMetaClassBase12safeMetaCastEPKS_PK11OSMetaClass
__ZN24IOBufferMemoryDescriptor17inTaskWithOptionsEP4taskjmm
__ZN8IOMapper7gSystemE
__ZN8IOMapper9metaClassE
__ZNK15OSMetaClassBase8metaCastEPKc
__ZNK9IOService10isInactiveEv
___bzero
___stack_chk_fail
___stack_chk_guard
_kOSBooleanTrue
_kernel_task
_orchard_check_release
_orchard_check_setup' ]] || {
    echo "Unexpected CameraMapper imports" >&2
    exit 1
}
mkdir -p "$out/mock/IOKit/pci" "$out/mock/mach"
for f in IOKit/{IOLib,IOMapper,IODMACommand,IOBufferMemoryDescriptor,pci/IOPCIDevice}.h mach/task.h; do
    ln -s "$PWD/tests/camera_mapper_fixture.hpp" "$out/mock/$f"
done
host=("${options[@]}" -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Itests -I"$out/mock")
xcrun clang "${host[@]}" -std=c11 -c "$out/oc_cio2.c" -o "$out/host.o"
xcrun clang++ "${host[@]}" -std=c++17 camera/mapper/CameraMapper.cpp tests/camera_mapper.cpp \
    "$out/host.o" -o "$out/check"
"$out/check"
# Rebuild both sides for the separate capture ABI. The fixture has no
# devices or MMIO. Exercise the exact gate which precedes bus mastering.
host+=(-DORCHARD_MAPPED_VIDEO)
xcrun clang "${host[@]}" -std=c11 -c "$out/oc_cio2.c" -o "$out/mapped.o"
xcrun clang++ "${host[@]}" -std=c++17 camera/mapper/CameraMapper.cpp tests/camera_mapper.cpp \
    "$out/mapped.o" -o "$out/mapped"
"$out/mapped"
xcrun clang++ "${host[@]}" -DORCHARD_DOMAIN_LEASE -std=c++17 camera/mapper/CameraMapper.cpp tests/camera_mapper.cpp \
    "$out/mapped.o" -o "$out/leased"
"$out/leased"
