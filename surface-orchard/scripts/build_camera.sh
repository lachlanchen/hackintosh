#!/bin/bash
# Build Orchard Camera components. Build only: never loads, installs or reboots.
#   scripts/build_camera.sh kext    -> build/camera/OrchardCamera.kext
#   scripts/build_camera.sh tools   -> build/camera/orchard-cam
set -euo pipefail
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
sdk=$(xcrun --sdk macosx --show-sdk-path)
what=${1:-all}
mapped=0
expire_seal=0
station_video=0
board=0
lease=0
pmu=0
audit=0
physical_gpio=0
independent=0
passive=0
if [[ $what == mapped-passive ]]; then passive=1; what=mapped-independent; fi
if [[ $what == mapped-independent ]]; then independent=1; what=mapped-gpio; fi
if [[ $what == mapped-gpio ]]; then physical_gpio=1; what=mapped-audit; fi
if [[ $what == mapped-audit ]]; then audit=1; what=mapped-pmu; fi
if [[ $what == mapped-pmu ]]; then pmu=1; what=mapped-lease; fi
if [[ $what == mapped-lease ]]; then lease=1; what=mapped-board; fi
if [[ $what == mapped-video || $what == mapped-expiry || $what == mapped-station || $what == mapped-board ]]; then
  [[ $# == 1 && $(xcrun --sdk macosx --show-sdk-version) == 15.2 ]]
  mkdir -p build
  if [[ $what == mapped-board ]]; then board=1; fi
  if [[ $what == mapped-station || $board == 1 ]]; then station_video=1; fi
  if [[ $what == mapped-expiry || $station_video == 1 ]]; then expire_seal=1; fi
  ORCHARD_CAMERA_OUT=$(mktemp -d "$PWD/build/$what.XXXXXXXX")
  echo "Mapped video build: $ORCHARD_CAMERA_OUT"
  mapped=1
  what=ir-preview
fi
out=${ORCHARD_CAMERA_OUT:-build/camera}
if [[ $what == rear-bars || $what == dual-video || $what == device-video || $what == ir-guard || $what == ir-trial || $what == ir-preview ]]; then out=${ORCHARD_CAMERA_OUT:-build/$what}; fi
mkdir -p "$out"

build_kext() {
  local deps=${ORCHARD_SENSOR_DEPS:-}
  if [[ -z "$deps" ]]; then
    for d in "$PWD"/build/typecover.*/Dependencies; do
      if [[ -f "$d/VoodooSerial/VoodooSerial/Info.plist" && -f "$d/VoodooGPIO/VoodooGPIO/VoodooGPIO.hpp" ]]; then deps="$d"; break; fi
    done
  fi
  [[ -n "$deps" && $(git -C "$deps/VoodooSerial" rev-parse HEAD) == 71e459e2dae79593808dc968f7e4c8e5bbb56163 &&
     $(git -C "$deps/VoodooGPIO" rev-parse HEAD) == d9bf9fdd15c32004c21df6090cc58e868b279dab ]] || {
    echo "Provide the pinned BigSurface dependencies via ORCHARD_SENSOR_DEPS (see build_typecover.sh)" >&2; return 1;
  }
  local obj; obj=$(mktemp -d "$out/obj.XXXXXX")
  local kflags=(-target x86_64-apple-macos15.2 -isysroot "$sdk" -mkernel -Os -DKERNEL -DKERNEL_PRIVATE=0
    -nostdinc -isystem "$sdk/System/Library/Frameworks/Kernel.framework/Headers"
    -isystem "$deps" -Icamera/include -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -fno-builtin -fno-common)
  local name=OrchardCamera src=OrchardCamera info=Info
  local extra=()
  if [[ $what == ir-pattern ]]; then
    # Unlinked kernel object only. Never add this variant to an existing boot.
    python3 tools/ov8865_profile.py "${ORCHARD_OV8865_SOURCE:?provide pinned OV8865 source}" "$obj"
    xcrun clang++ "${kflags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext \
      -Wall -Wextra -Werror -Wframe-larger-than=2048 -Wno-deprecated-declarations -Wno-unused-parameter \
      -DORCHARD_FIXED_FRAME -DORCHARD_SCENE_FRAME -DORCHARD_SCENE_WARMUP=3 \
      -DORCHARD_VIDEO_BURST -DORCHARD_VIDEO_LIVE -DORCHARD_NATIVE_FIELD -DORCHARD_PACKED_FIELD \
      -DORCHARD_REAR_ID -DORCHARD_REAR_LIVE -DORCHARD_IR_ID -DORCHARD_IR_GUARD -DORCHARD_IR_PATTERN \
      -Icamera/core -I"$pattern" -I"$obj" -c camera/kext/FrontVideo.cpp -o "$obj/ir-pattern.o"
    file "$obj/ir-pattern.o"
    return
  fi
  if [[ $what == rear-meter ]]; then
    # Only when explicitly requested with the pinned kernel dependencies.
    # Compile unlinked objects. Do not emit an installable trial bundle.
    for hz in 50 60; do
      xcrun clang++ "${kflags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext \
        -Wall -Wextra -Werror -Wno-deprecated-declarations -Wno-unused-parameter \
        -DORCHARD_FIXED_FRAME -DORCHARD_SCENE_FRAME -DORCHARD_SCENE_WARMUP=3 \
        -DORCHARD_VIDEO_BURST -DORCHARD_VIDEO_LIVE -DORCHARD_NATIVE_FIELD -DORCHARD_PACKED_FIELD \
        -DORCHARD_REAR_ID -DORCHARD_REAR_LIVE -DORCHARD_REAR_METER_TEST="$hz" \
        -Icamera/core -I"$out/rear-meter" -c camera/kext/FrontVideo.cpp -o "$obj/rear-$hz.o"
      file "$obj/rear-$hz.o"
    done
    return
  fi
  if [[ $what == ir-trial || $what == ir-preview ]]; then
    test_ir_guard
    xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Wl,-reproducible camera/tools/ir_pattern.c \
      -framework IOKit -framework CoreFoundation -o "$out/ir-pattern"
    kflags+=(-DORCHARD_IR_ID -DORCHARD_IR_GUARD -DORCHARD_IR_PATTERN -I"$pattern" -Wframe-larger-than=2048)
    if [[ $what == ir-preview ]]; then
      xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Wl,-reproducible -DORCHARD_IR_PREVIEW \
        camera/tools/ir_pattern.c -framework IOKit -framework CoreFoundation -o "$out/ir-still"
      kflags+=(-DORCHARD_IR_PREVIEW)
    fi
    local what=dual-video
  elif [[ $what == ir-guard ]]; then
    test_ir_guard
    xcrun clang -std=c11 -O2 -Wall -Wextra -Werror camera/tools/ir_guard.c \
      -framework IOKit -framework CoreFoundation -o "$out/ir-guard"
    kflags+=(-DORCHARD_IR_ID -DORCHARD_IR_GUARD)
    local what=dual-video
  elif [[ $what == device-video ]]; then
    xcrun clang++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -Icamera/include \
      tests/camera_infrared_id.cpp -o "$out/test-ir-id"
    "$out/test-ir-id"
    xcrun clang -std=c11 -DORCHARD_IR_ID -O2 -Wall -Wextra -Werror camera/tools/front_id.c \
      -framework IOKit -framework CoreFoundation -o "$out/ir-id"
    kflags+=(-DORCHARD_IR_ID)
    local what=dual-video
  fi
  if [[ $what == rear-bars || $what == dual-video ]]; then
    [[ -n ${ORCHARD_CAMERA_SIGNED_EXTENSION:-} && -n ${ORCHARD_OV8865_SOURCE:-} ]] || {
      echo "Require the signed extension and pinned OV8865 source for the offline rear build" >&2; return 1;
    }
    python3 tools/ov8865_profile.py "$ORCHARD_OV8865_SOURCE" "$obj"
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -Icamera/include -I"$obj" \
      tests/camera_rear_calibration.cpp -o "$out/test-rear-calibration"
    "$out/test-rear-calibration"
    if [[ $what == rear-bars ]]; then
      xcrun clang -std=c11 -DORCHARD_REAR_BARS -O2 -Wall -Wextra -Werror \
        camera/tools/front_id.c -framework IOKit -framework CoreFoundation -o "$out/rear-bars"
      kflags+=(-DORCHARD_REAR_BARS)
    else
      kflags+=(-DORCHARD_REAR_LIVE)
    fi
    test_packed
    if [[ $what == dual-video ]]; then
      xcrun clang++ -arch x86_64 -std=c++17 -Os -Wall -Wextra -Werror -DORCHARD_FIXED_FRAME \
        -DORCHARD_SCENE_WARMUP=3 -DORCHARD_VIDEO_BURST -DORCHARD_VIDEO_LIVE -DORCHARD_NATIVE_FIELD \
        -DORCHARD_PACKED_FIELD -DORCHARD_REAR_ID -DORCHARD_REAR_LIVE -Icamera/include -Icamera/core -I"$obj" \
        tests/camera_live.cpp "$out/live-io.o" -o "$out/test-dual-live"
      "$out/test-dual-live"
    fi
    kflags+=(-DORCHARD_PACKED_FIELD -I"$obj")
    local ORCHARD_SCENE_WARMUP=3 ORCHARD_REAR_ID=1 ORCHARD_VIDEO_LIVE=1
    local ORCHARD_VIDEO_BURST=1 ORCHARD_NATIVE_FIELD=1 what=front-video
  fi
  if [[ $what == front-frame || $what == front-video ]]; then
    name=OrchardFrontFrame; src=FrontFrame; info=FrontFrame; kflags+=(-DORCHARD_FIXED_FRAME -Icamera/core)
    if [[ $what == front-video ]]; then
      name=OrchardFrontVideo; src=FrontVideo; info=FrontVideo; kflags+=(-DORCHARD_SCENE_FRAME)
      if [[ ${ORCHARD_SCENE_WARMUP:-0} == 3 ]]; then
        kflags+=(-DORCHARD_SCENE_WARMUP=3)
        if [[ ${ORCHARD_REAR_ID:-0} == 1 ]]; then kflags+=(-DORCHARD_REAR_ID); fi
        if [[ ${ORCHARD_VIDEO_LIVE:-0} == 1 ]]; then
          [[ ${ORCHARD_VIDEO_BURST:-0} == 1 ]] || { echo "Live trial requires the video profile" >&2; return 1; }
          kflags+=(-DORCHARD_VIDEO_LIVE)
          if [[ ${ORCHARD_NATIVE_FIELD:-0} == 1 ]]; then kflags+=(-DORCHARD_NATIVE_FIELD); fi
        fi
        if [[ ${ORCHARD_VIDEO_BURST:-0} == 1 ]]; then
          [[ ${ORCHARD_REAR_ID:-0} == 1 ]] || { echo "Video trial requires the combined profile" >&2; return 1; }
          kflags+=(-DORCHARD_VIDEO_BURST)
        fi
      elif [[ ${ORCHARD_SCENE_WARMUP:-0} != 0 ]]; then
        echo "Unsupported scene warmup" >&2; return 1
      fi
      if [[ -n ${ORCHARD_CAMERA_SIGNED_EXTENSION:-} ]]; then
        local team
        team=$(python3 tools/front_camera_identity.py "$ORCHARD_CAMERA_SIGNED_EXTENSION")
        kflags+=("-DORCHARD_FRONT_TEAM=\"$team\"")
      fi
    fi
    if [[ $mapped == 1 ]]; then
      if [[ $board == 1 ]]; then
        cp fusion/{TrialPeers.hpp,BoardGate.inc} "$obj/"
        /usr/bin/patch -d "$obj" -F 0 -p1 < trials/board-peers.patch
        if [[ $audit == 1 ]]; then
          /usr/bin/patch -d "$obj" -F 0 -p1 < trials/audit-peers.patch
        fi
        kflags+=(-I"$obj" -DORCHARD_STATION_LEASE)
        if [[ $lease == 1 ]]; then kflags+=(-DORCHARD_DOMAIN_LEASE -Igpu/gp106); fi
        if [[ $pmu == 1 ]]; then
          kflags+=(-DORCHARD_HOST_SURVEY -DORCHARD_BOOT_LIMITS -DORCHARD_PMU_WINDOW)
        fi
      fi
      kflags+=(-DORCHARD_MAPPED_VIDEO -Icamera/mapper -Ifusion)
      if [[ $physical_gpio == 1 ]]; then kflags+=(-DORCHARD_PHYSICAL_GPIO); fi
      if [[ $expire_seal == 1 ]]; then kflags+=(-DORCHARD_IR_EXPIRED_SEAL); fi
      if [[ $station_video == 1 ]]; then kflags+=(-DORCHARD_STATION_VIDEO); fi
      if [[ $independent == 1 ]]; then kflags+=(-DORCHARD_INDEPENDENT_VIDEO); fi
      if [[ $passive == 1 ]]; then kflags+=(-DORCHARD_INDEPENDENT_IR); fi
      xcrun clang++ "${kflags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext \
        -Wall -Wextra -Werror -Wno-deprecated-declarations -c camera/mapper/CameraMapper.cpp -o "$obj/domain.o"
      extra+=("$obj/domain.o")
    fi
    xcrun clang "${kflags[@]}" -std=c11 -Wall -Werror -c camera/core/oc_cio2.c -o "$obj/cio2.o"
    xcrun clang++ "${kflags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wno-deprecated-declarations -c camera/kext/FrameMemory.cpp -o "$obj/memory.o"
    extra+=("$obj/cio2.o" "$obj/memory.o")
  fi
  if [[ $what == sensor-id ]]; then name=OrchardFrontID; src=FrontID; info=FrontID; kflags+=(-DORCHARD_ID_ONLY); fi
  xcrun clang "${kflags[@]}" -c camera/kext/Module.c -o "$obj/module.o"
  xcrun clang++ "${kflags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
    -Wno-deprecated-declarations -Wno-unused-parameter -c "camera/kext/$src.cpp" -o "$obj/camera.o"
  local b="$out/$name.kext/Contents"
  mkdir -p "$b/MacOS"
  xcrun clang++ -target x86_64-apple-macos15.2 -isysroot "$sdk" -nostdlib -Wl,-kext -Wl,-reproducible \
    "$obj/module.o" "$obj/camera.o" ${extra[@]+"${extra[@]}"} -lkmodc++ -lkmod -lcc_kext -o "$b/MacOS/$name"
  cp "camera/kext/$info.plist" "$b/Info.plist"
  if [[ $mapped == 1 ]]; then
    local prefix="IOKitPersonalities.Front camera protected scene"
    plutil -insert "$prefix.IOPCIUseDeviceMapper" -bool YES "$b/Info.plist"
    plutil -insert "$prefix.IOPropertyMatch.orchard,cio2-mapped" -data AQ== "$b/Info.plist"
    plutil -insert "$prefix.IOPropertyMatch.orchard,passive-preview" -data AQ== "$b/Info.plist"
    if [[ $expire_seal == 1 ]]; then
      plutil -insert "$prefix.IOPropertyMatch.orchard,cio2-expired-seal" -data AQ== "$b/Info.plist"
    fi
    if [[ $independent == 1 ]]; then
      plutil -insert "$prefix.IOPropertyMatch.orchard,independent-video" -data AQ== "$b/Info.plist"
      if [[ $passive == 1 ]]; then
        plutil -insert "$prefix.IOPropertyMatch.orchard,independent-passive" -data AQ== "$b/Info.plist"
      fi
    elif [[ $station_video == 1 ]]; then
      plutil -insert "$prefix.IOPropertyMatch.orchard,station-video" -data AQ== "$b/Info.plist"
    fi
  fi
  plutil -lint "$b/Info.plist" >/dev/null
  codesign -s - -f "$out/$name.kext" >/dev/null 2>&1
  rm -rf "$obj"
  echo "built $out/$name.kext ($(shasum -a 256 "$b/MacOS/$name" | cut -c1-16))"
}

build_tools() {
  xcrun clang -std=c11 -O2 -Wall -Wextra -Werror camera/tools/front_field.c \
    -framework IOKit -framework CoreFoundation -o "$out/front-field"
  xcrun clang -std=c11 -DORCHARD_REAR_ID -O2 -Wall -Wextra -Werror camera/tools/front_id.c \
    -framework IOKit -framework CoreFoundation -o "$out/rear-id"
  xcrun clang -std=c11 -DORCHARD_FIXED_FRAME -O2 -Wall -Wextra -Werror camera/tools/front_id.c \
    -framework IOKit -framework CoreFoundation -o "$out/front-frame"
  xcrun clang -std=c11 -O2 -Wall -Wextra -Werror camera/tools/front_id.c -framework IOKit \
    -framework CoreFoundation -o "$out/front-id"
  xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Icamera/include -Icamera/core \
    camera/tools/orchard_cam.c camera/core/*.c -framework IOKit -framework CoreFoundation -o "$out/orchard-cam"
  echo "built $out/orchard-cam"
}

test_ir_receiver() {
  local target=$1
  local flags=(-arch x86_64 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined
               -fno-sanitize-recover=all -DORCHARD_FIXED_FRAME -Icamera/include -Icamera/core)
  xcrun clang++ -std=c++17 "${flags[@]}" tests/camera_infrared_mappings.cpp -o "$target/test-ir-mappings"
  "$target/test-ir-mappings"
  xcrun clang -std=c11 "${flags[@]}" -DORCHARD_SCENE_WARMUP=3 tests/camera_infrared_receiver.c \
    camera/core/oc_isp.c -o "$target/test-ir-receiver"
  "$target/test-ir-receiver"
}

test_ir_guard() {
  xcrun clang++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Icamera/include tests/camera_infrared_safety.cpp -o "$out/test-ir-guard"
  "$out/test-ir-guard"
}

test_packed() {
  xcrun clang++ -arch x86_64 -std=c++17 -Os -Wall -Wextra -Werror -DORCHARD_NATIVE_FIELD \
    -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -fno-builtin -Icamera/include \
    tests/camera_packed.cpp -o "$out/test-packed"
  "$out/test-packed"
  local flags=(-arch x86_64 -Os -Wall -Wextra -Werror -DORCHARD_FIXED_FRAME -DORCHARD_SCENE_WARMUP=3
    -DORCHARD_VIDEO_BURST -DORCHARD_VIDEO_LIVE -DORCHARD_NATIVE_FIELD -DORCHARD_PACKED_FIELD
    -Icamera/include -Icamera/core)
  xcrun clang -std=c11 "${flags[@]}" -c tests/camera_live_io.c -o "$out/live-io.o"
  xcrun clang++ -std=c++17 "${flags[@]}" tests/camera_live.cpp "$out/live-io.o" -o "$out/test-live"
  "$out/test-live"
}

compile_stream() {
  xcrun clang -target x86_64-apple-macos15.0 -isysroot "$sdk" -fobjc-arc -O2 -Wall -Wextra -Werror \
    -Icamera/core -Icamera/cmio "$1" camera/cmio/{FrontProvider,FrontInput,FrontPump,FrontSamples}.m \
    camera/core/{oc_isp,oc_enhance}.c -framework Foundation -framework IOKit -framework CoreMediaIO \
    -framework CoreMedia -framework CoreVideo -framework Security -o "$2"
}

case $what in
  call-timing)
    xcrun clang -target x86_64-apple-macos15.0 -isysroot "$sdk" -fobjc-arc -O3 -Wall -Wextra -Werror \
      -Icamera/core -Icamera/cmio tests/camera_call_timing.m camera/cmio/FrontSamples.m \
      camera/core/{oc_isp,oc_enhance}.c -framework Foundation -framework CoreVideo \
      -framework CoreMedia -o "$out/test-call-timing"
    "$out/test-call-timing"
    ;;
  ir-pattern|ir-trial|ir-preview)
    pattern=$(mktemp -d "$out/ir-pattern.XXXXXXXX")
    python3 tools/ov7251_profile.py "${ORCHARD_OV7251_SOURCE:?provide pinned OV7251 source}" --pattern-build "$pattern"
    flags=(-arch x86_64 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined
           -fno-sanitize-recover=all -Icamera/include -Icamera/core -I"$pattern")
    xcrun clang++ -std=c++17 "${flags[@]}" tests/camera_infrared_pattern.cpp -o "$pattern/pattern"
    "$pattern/pattern"
    xcrun clang++ -std=c++17 "${flags[@]}" tests/camera_ir_preview.cpp -o "$pattern/preview"
    "$pattern/preview"
    if [[ $mapped == 1 ]]; then
      if [[ $independent == 1 ]]; then
        xcrun clang++ -std=c++17 "${flags[@]}" tests/independent_devices.cpp -o "$pattern/devices"
        "$pattern/devices"
        if [[ $passive == 1 ]]; then
          xcrun clang++ -std=c++17 "${flags[@]}" -DORCHARD_INDEPENDENT_IR tests/independent_devices.cpp -o "$pattern/passive"
          "$pattern/passive"
        fi
      fi
      if [[ $physical_gpio == 1 ]]; then
        xcrun clang++ -std=c++17 "${flags[@]}" tests/camera_gpio_page.cpp -o "$pattern/gpio"
        "$pattern/gpio"
      fi
      xcrun clang++ -std=c++17 "${flags[@]}" tests/camera_expired_seal.cpp -o "$pattern/seal"
      "$pattern/seal"
      xcrun clang++ -std=c++17 "${flags[@]}" -DORCHARD_IR_EXPIRED_SEAL tests/camera_expired_seal.cpp -o "$pattern/expiry"
      "$pattern/expiry"
      if [[ $station_video == 1 ]]; then
        xcrun clang++ -std=c++17 "${flags[@]}" -DORCHARD_IR_EXPIRED_SEAL -DORCHARD_STATION_VIDEO \
          tests/camera_expired_seal.cpp -o "$pattern/station"
        "$pattern/station"
      fi
    fi
    xcrun clang -std=c11 "${flags[@]}" tests/camera_ir_helper.c -framework CoreFoundation -o "$pattern/helper"
    "$pattern/helper"
    xcrun clang -std=c11 "${flags[@]}" -DORCHARD_IR_PREVIEW tests/camera_ir_helper.c \
      -framework CoreFoundation -o "$pattern/still"
    "$pattern/still"
    test_ir_receiver "$pattern"
    build_kext
    ;;
  rear-meter)
    # No driver output. Exercise both profiles using a simulated sensor.
    meter="$out/rear-meter"
    mkdir -p "$meter"
    python3 tools/ov8865_profile.py "${ORCHARD_OV8865_SOURCE:?provide pinned OV8865 source}" "$meter"
    flags=(-arch x86_64 -O1 -Wall -Wextra -Werror -DORCHARD_FIXED_FRAME -DORCHARD_SCENE_WARMUP=3
           -DORCHARD_VIDEO_BURST -DORCHARD_VIDEO_LIVE -DORCHARD_NATIVE_FIELD -DORCHARD_PACKED_FIELD
           -DORCHARD_REAR_ID -DORCHARD_REAR_LIVE -Icamera/include -Icamera/core -I"$meter"
           -fsanitize=address,undefined -fno-sanitize-recover=all)
    xcrun clang++ -std=c++17 "${flags[@]}" tests/camera_rear_meter.cpp -o "$meter/meter"
    "$meter/meter"
    xcrun clang -std=c11 "${flags[@]}" -c tests/camera_live_io.c -o "$meter/io.o"
    for hz in 50 60; do
      xcrun clang++ -std=c++17 "${flags[@]}" -DORCHARD_REAR_METER_TEST="$hz" \
        tests/camera_live.cpp "$meter/io.o" -o "$meter/live-$hz"
      "$meter/live-$hz"
    done
    if [[ -n ${ORCHARD_SENSOR_DEPS:-} ]]; then build_kext; fi
    ;;
  cmio)
    b="$out/art.lazying.orchard-camera-viewer.front.systemextension/Contents"
    mkdir -p "$b/MacOS"
    compile_stream camera/cmio/main.m "$b/MacOS/OrchardFrontExtension"
    cp camera/cmio/Info.plist "$b/Info.plist"
    plutil -lint "$b/Info.plist" camera/cmio/Front.entitlements
    echo "Built unprovisioned development bundle. No activation or installation."
    ;;
  normal-field)
    xcrun clang -arch x86_64 -std=c11 -O2 -Wall -Wextra -Werror -Wl,-reproducible \
      camera/tools/front_field.c -framework IOKit -framework CoreFoundation -o "$out/front-field-normal"
    codesign -f -s - --identifier art.lazying.surface-orchard.front-field "$out/front-field-normal"
    codesign --verify --strict "$out/front-field-normal"
    ;;
  test)
    test_ir_guard
    xcrun clang++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -Icamera/include \
      tests/camera_infrared_id.cpp -o "$out/test-ir-id"
    "$out/test-ir-id"
    test_ir_receiver "$out"
    if [[ -n ${ORCHARD_OV7251_SOURCE:-} ]]; then
      python3 tools/ov7251_profile.py "$ORCHARD_OV7251_SOURCE"
    fi
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -Icamera/include tests/camera_rear_id.cpp \
      -o "$out/test-rear-id"
    "$out/test-rear-id"
    xcrun clang -std=c11 -Wall -Wextra -Werror -DORCHARD_SCENE_WARMUP=3 \
      -Icamera/include -Icamera/core tests/camera_rear_pattern.c -o "$out/test-rear-pattern"
    "$out/test-rear-pattern"
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -Icamera/include tests/camera_scene_packet.cpp \
      -o "$out/test-scene-packet"
    "$out/test-scene-packet"
    xcrun clang -std=c11 -Wall -Wextra -Werror tests/camera_front_cci.c -o "$out/test-front-cci"
    "$out/test-front-cci"
    xcrun clang -std=c11 -Wall -Wextra -Werror -Icamera/include -Icamera/core tests/camera_ring.c \
      camera/core/oc_hw.c -framework IOKit -framework CoreFoundation -o "$out/test-ring"
    "$out/test-ring"
    xcrun clang -std=c11 -Wall -Wextra -Werror -DORCHARD_SCENE_WARMUP=3 -Icamera/include -Icamera/core \
      tests/camera_ring.c camera/core/oc_hw.c -framework IOKit -framework CoreFoundation -o "$out/test-settled-ring"
    "$out/test-settled-ring"
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -Icamera/include tests/camera_field.cpp -o "$out/test-field"
    "$out/test-field"
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -Os -DORCHARD_NATIVE_FIELD -Icamera/include \
      tests/camera_field.cpp -o "$out/test-native-field"
    "$out/test-native-field"
    test_packed
    xcrun clang -std=c11 -Wall -Wextra -Werror -DORCHARD_VIDEO_LIVE -DORCHARD_NATIVE_FIELD \
      -Icamera/include -Icamera/core tests/camera_native_ring.c -o "$out/test-native-ring"
    "$out/test-native-ring"
    xcrun clang -std=c11 -Wall -Wextra -Werror -DORCHARD_SCENE_WARMUP=3 -DORCHARD_VIDEO_BURST -DORCHARD_VIDEO_LIVE \
      -DORCHARD_NATIVE_FIELD -Icamera/include -Icamera/core tests/camera_ring.c camera/core/oc_hw.c -framework IOKit \
      -framework CoreFoundation -o "$out/test-video-ring"
    "$out/test-video-ring"
    xcrun clang -std=c11 -Wall -Wextra -Werror -Icamera/include -Icamera/core tests/camera_isp_test.c \
      camera/core/oc_isp.c -o "$out/test-camera-isp"
    "$out/test-camera-isp"
    xcrun clang -std=c11 -O2 -Wall -Wextra -Werror tests/camera_isp_rows.c -o "$out/test-isp-rows"
    "$out/test-isp-rows"
    xcrun clang -std=c11 -O3 -Wall -Wextra -Werror -Icamera/core tests/camera_enhanced.c \
      camera/core/{oc_isp,oc_enhance}.c -o "$out/test-enhanced"
    "$out/test-enhanced"
    xcrun clang -std=c11 -O3 -Wall -Wextra -Werror -Icamera/core tests/camera_chroma.c \
      camera/core/{oc_isp,oc_enhance}.c -o "$out/test-chroma"
    "$out/test-chroma"
    xcrun clang -std=c11 -O3 -Wall -Wextra -Werror -Icamera/core tests/camera_balance.c \
      camera/core/{oc_isp,oc_enhance}.c -o "$out/test-balance"
    "$out/test-balance"
    xcrun clang -std=c11 -O3 -Wall -Wextra -Werror -Icamera/core tests/camera_lens.c \
      camera/core/{oc_isp,oc_enhance}.c -o "$out/test-lens"
    "$out/test-lens"
    xcrun clang -std=c11 -Os -Wall -Wextra -Werror -Icamera/core tests/camera_enhanced.c \
      camera/core/{oc_isp,oc_enhance}.c -o "$out/test-enhanced-small"
    xcrun clang -std=c11 -O3 -DOC_ISP_SCALAR -Wall -Wextra -Werror -Icamera/core tests/camera_enhanced.c \
      camera/core/{oc_isp,oc_enhance}.c -o "$out/test-enhanced-scalar"
    compare_quality() {
      "$1" --comparison-frames | /usr/bin/shasum -a 256
    }
    speed=$(compare_quality "$out/test-enhanced")
    small=$(compare_quality "$out/test-enhanced-small")
    [[ "$speed" == "$small" ]] || { echo "Different RAW output at -O3 and -Os" >&2; exit 1; }
    scalar=$(compare_quality "$out/test-enhanced-scalar")
    [[ "$speed" == "$scalar" ]] || { echo "Different scalar and SIMD RAW output" >&2; exit 1; }
    echo "Matched 3232 synthetic conversions at -O3, -Os and scalar."
    xcrun clang -fobjc-arc -Wall -Wextra -Werror -Icamera/core -Icamera/cmio tests/camera_samples.m \
      camera/cmio/FrontSamples.m camera/core/{oc_isp,oc_enhance}.c -framework Foundation -framework CoreVideo \
      -framework CoreMedia -o "$out/test-front-samples"
    "$out/test-front-samples"
    compile_stream tests/camera_front_stream.m "$out/test-front-stream"
    "$out/test-front-stream"
    xcrun swiftc -swift-version 5 -target x86_64-apple-macos15.0 -sdk "$sdk" \
      -DORCHARD_FORMAT_TEST camera/tools/PublishedVideo.swift \
      camera/viewer/{FirstVideoFrame,CameraQuality}.swift tests/camera_viewer_frame.swift -o "$out/test-viewer-frame"
    "$out/test-viewer-frame"
    echo "Front camera BGRA sample, timestamp and pool tests passed."
    echo "Front CCI and frame ring host tests passed (partial frame rejected)."
    ;;
  viewer)
    b="$out/Orchard Camera.app/Contents"
    mkdir -p "$b/MacOS"
    xcrun swiftc -O -swift-version 5 -target x86_64-apple-macos15.0 -sdk "$sdk" \
      camera/viewer/{main,FirstVideoFrame,CameraQuality}.swift -o "$b/MacOS/OrchardCameraViewer"
    cp camera/viewer/Info.plist "$b/"
    mkdir -p "$b/Resources"
    cp camera/viewer/OrchardCamera.icns "$b/Resources/"
    # The standalone viewer must not claim the installed extension host's identity.
    plutil -replace CFBundleIdentifier -string art.lazying.orchard-camera-preview "$b/Info.plist"
    codesign -s - -f "${b%/Contents}"
    codesign --verify --strict "${b%/Contents}"
    ;;
  kext|sensor-id|front-frame|front-video|rear-bars|dual-video|device-video|ir-guard) build_kext ;;
  tools) build_tools ;;
  all) build_kext; build_tools ;;
  *) echo "usage: $0 [kext|sensor-id|front-frame|front-video|rear-bars|rear-meter|dual-video|device-video|ir-guard|ir-pattern|ir-trial|ir-preview|mapped-video|mapped-expiry|mapped-station|mapped-board|mapped-lease|mapped-pmu|mapped-audit|mapped-gpio|mapped-independent|mapped-passive|normal-field|tools|viewer|cmio|call-timing|test|all]" >&2; exit 2 ;;
esac
