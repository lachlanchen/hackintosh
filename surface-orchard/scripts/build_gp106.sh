#!/bin/bash
# Build and host-test only. No EFI, NVRAM, kernel or system changes.
set -euo pipefail
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
sdk=$(xcrun --sdk macosx --show-sdk-path)
[[ $(xcrun --sdk macosx --show-sdk-version) == 15.2 ]]
mkdir -p build
out=$(mktemp -d "$PWD/build/gp106.XXXXXX")
flags=(-target x86_64-apple-macos15.2 -isysroot "$sdk" -mkernel -Os -DKERNEL
       -nostdinc -isystem "$sdk/System/Library/Frameworks/Kernel.framework/Headers" -mno-red-zone -mno-mmx -mno-sse -mno-sse2
       -fno-builtin -fno-common)
extra=()
dma_headers() {
  local header
  mkdir -p "$out/fixture"/{IOKit,libkern,mach}
  for header in IOKit/{IOTypes,IOBufferMemoryDescriptor,IODMACommand,IOLib}.h libkern/OSByteOrder.h mach/task.h; do
    ln -s "$PWD/tests/gp106_dma_fixture.hpp" "$out/fixture/$header"
  done
}
probe_headers() {
  local header
  mkdir -p "$out/probe"/{IOKit/pci,mach,kern}
  for header in IOKit/{pci/IOPCIDevice,IOMapper,IOMemoryDescriptor}.h mach/task.h kern/clock.h; do
    ln -s "$PWD/tests/gp106_probe_fixture.hpp" "$out/probe/$header"
  done
}
mode=${1:-identity}
status_only=false
settle=false
limits=false
lines=false
if [[ $mode == power-lines ]]; then
  lines=true
  mode=power-limits
fi
if [[ $mode == power-limits ]]; then
  limits=true
  mode=power-settle
fi
if [[ $mode == power-settle ]]; then
  settle=true
  mode=power-fenced
fi
fenced=false
if [[ $mode == power-fenced ]]; then
  fenced=true
  mode=power-state
fi
if [[ $mode == power-state ]]; then
  status_only=true
  mode=audit
  set -- "$mode"
fi
capture=false
if [[ $mode == capture ]]; then
  capture=true
  mode=one
  set -- "$mode"
fi
nested_copy=false
if [[ $mode == nested-copy || $mode == nested-copy-tsan ]]; then
  nested_copy=true
  mode=${mode/nested-copy/cold-surface}
fi
cold_service=false
cold_surface=false
if [[ $mode == cold-surface || $mode == cold-surface-tsan ]]; then
  cold_surface=true
  mode=${mode/cold-surface/cold-service}
fi
if [[ $mode == cold-service || $mode == cold-service-tsan ]]; then
  cold_service=true
  mode=${mode/cold-service/cold-watch}
  set -- "$mode"
fi
nested_load=false
nested_post=false
nested_routes=false
case ${mode%-tsan} in
  nested-routes) nested_routes=true; nested_load=true; nested_post=true ;;
  nested-load) nested_load=true; nested_post=true ;;
  nested-post) nested_post=true ;;
esac
if $nested_post; then
  if [[ $mode == *-tsan ]]; then mode=nested-decode-tsan; else mode=nested-decode; fi
fi
if [[ $mode == nested || $mode == nested-tsan || $mode == nested-port || $mode == nested-port-tsan ||
      $mode == nested-poll || $mode == nested-poll-tsan || $mode == nested-decode || $mode == nested-decode-tsan ||
      $mode == one || $mode == record-window || $mode == shape-window || $mode == cold-bank || $mode == cold-bank-tsan ||
      $mode == cold-open || $mode == cold-open-tsan || $mode == cold-watch || $mode == cold-watch-tsan ]]; then
  # The public 15.2 Kernel.framework omits the libkern digest declarations.
  crypto_sdk=external/MarvellW8897/MacKernelSDK
  [[ $(git -C "$crypto_sdk" rev-parse HEAD) == 3f750085caa17ec3a7880f11c11bf4f48cd6a164 ]]
  changes=$(git -C "$crypto_sdk" status --porcelain -- Headers)
  [[ -z $changes ]]
  flags+=(-idirafter "$PWD/$crypto_sdk/Headers")
fi
routes=false
if [[ $mode == pmu-routes || $mode == pmu-routes-tsan ]]; then
  routes=true
  mode=${mode/pmu-routes/pmu-post}
fi
post=false
if [[ $mode == pmu-post || $mode == pmu-post-tsan ]]; then
  post=true
  mode=${mode/pmu-post/pmu-decode}
  set -- "$mode"
fi
audit=false
pace=false
owner=false
mirror=false
span=false
proof=false
step=false
bridge=false
dock=false
one=false
if [[ $mode == one ]]; then
  one=true
  mode=dock
fi
if [[ $mode == dock ]]; then
  dock=true
  mode=bridge
  echo "GP106 board build: $out"
fi
if [[ $mode == bridge ]]; then
  bridge=true
  mode=step
fi
if [[ $mode == step ]]; then
  step=true
  mode=proof
fi
if [[ $mode == proof ]]; then
  proof=true
  mode=span
fi
if [[ $mode == span ]]; then
  span=true
  mode=mirror
fi
if [[ $mode == mirror ]]; then
  mirror=true
  mode=owner
fi
if [[ $mode == owner ]]; then
  owner=true
  mode=pace
fi
choice=()
if [[ $mode == pace ]]; then
  pace=true
  mode=audit
fi
if [[ $mode == audit ]]; then
  audit=true
  choice=(-DORCHARD_BOARD_AUDIT)
  mode=pmu
fi
domain=false
host=false
if [[ $mode == host-survey || $mode == sizing || $mode == pmu ]]; then host=true; fi
if [[ $mode == lease || $host == true ]]; then domain=true; fi
if [[ $mode == drain || $domain == true ]]; then
  # Same inventory/board sequence; a different helper and power policy.
  set -- paths
  for sanitizer in address,undefined thread; do
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -DORCHARD_POWER_DRAIN ${choice[@]+"${choice[@]}"} \
      -fsanitize="$sanitizer" -fno-sanitize-recover=all tests/gp106_power.cpp -o "$out/power-test"
    "$out/power-test"
    if [[ $domain == true ]]; then
      xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize="$sanitizer" \
        -fno-sanitize-recover=all tests/domain_lease.cpp -o "$out/domain-test"
      "$out/domain-test"
    fi
  done
fi
case ${1:-identity} in
  nested|nested-tsan|nested-port|nested-port-tsan|nested-poll|nested-poll-tsan|nested-decode|nested-decode-tsan|nested-post|nested-post-tsan|nested-load|nested-load-tsan|nested-routes|nested-routes-tsan)
    sanitizer=address,undefined
    if [[ $mode == *-tsan ]]; then sanitizer=thread; fi
    opts=(-std=c++17 -Wall -Wextra -Werror -include gpu/gp106/NestedProfile.hpp)
    objects=()
    for unit in Vbios Devinit BankCatalog; do
      xcrun clang++ "${flags[@]}" "${opts[@]}" -fno-rtti -fno-exceptions -fapple-kext -fstack-protector-strong \
        -Wframe-larger-than=1024 -Wno-deprecated-declarations -fstack-usage \
        -c "gpu/gp106/$unit.cpp" -o "$out/$unit.o"
      objects+=("$out/$unit.o")
    done
    trace="$out/NestedDriver.o"
    xcrun ld -r -arch x86_64 -platform_version macos 15.2 15.2 "${objects[@]}" -o "$trace"
    python3 -B tools/gp106_imports.py nested-build "$trace"
    # Exercise the same transfer through the PPWR sequencer, without a
    # live transport, port, PCI owner, firmware pin or user-client method.
    xcrun clang++ "${flags[@]}" "${opts[@]}" -DORCHARD_PMU_SEQUENCE -Werror=shadow -fno-rtti -fno-exceptions \
      -fapple-kext -fstack-protector-strong -Wframe-larger-than=1024 -fstack-usage \
      -c gpu/gp106/PmuSequence.cpp -o "$out/PmuSequence.o"
    xcrun ld -r -arch x86_64 -platform_version macos 15.2 15.2 \
      "${objects[@]}" "$out/PmuSequence.o" -o "$out/NestedPmu.o"
    python3 -B tools/gp106_imports.py nested-pmu-build "$out/NestedPmu.o"
    if [[ $mode == nested-port* || $mode == nested-poll* || $mode == nested-decode* ]]; then
      python3 -B tools/build_pascal_launch.py
      probe_headers
      trace="$out/NestedPort.o"
      if [[ $mode == nested-poll* || $mode == nested-decode* ]]; then
        opts+=(-DORCHARD_PMU_POLL -DORCHARD_NESTED_POLL)
        trace="$out/NestedPoll.o"
        extra+=(--poll)
        if [[ $mode == nested-decode* ]]; then
          opts+=(-DORCHARD_PMU_DECODE -DORCHARD_NESTED_DECODE)
          trace="$out/NestedDecode.o"
          extra+=(--decode)
          if $nested_post; then
            trace="$out/NestedPost.o"
            opts+=(-DORCHARD_NESTED_POST -DORCHARD_PMU_POST -DORCHARD_CAPACITY_ONLY
                   -DORCHARD_INVENTORY_ONLY -DORCHARD_ENGINE_PATHS)
            extra+=(--post)
          fi
        fi
      fi
      units=(PmuPort)
      if $nested_post; then units+=(FrameProbe FrameArena); fi
      if $nested_load; then
        trace="$out/NestedLoad.o"
        opts+=(-DORCHARD_NESTED_LOAD)
        extra+=(--load)
        if $nested_routes; then
          trace="$out/NestedRoutes.o"
          units+=(EngineRoute)
          opts+=(-DORCHARD_NESTED_ROUTES -DORCHARD_PMU_ROUTES -DORCHARD_ROUTE_PROBE)
          extra+=(--routes)
        fi
        xcrun clang++ "${flags[@]}" "${opts[@]}" -DORCHARD_PMU_SEQUENCE -DORCHARD_PMU_PORT \
          -DORCHARD_NESTED_PORT -Werror=shadow -fno-rtti -fno-exceptions -fapple-kext \
          -fstack-protector-strong -Wframe-larger-than=1024 -fstack-usage \
          -c gpu/gp106/PmuSequence.cpp -o "$out/PmuLoad.o"
        objects+=("$out/PmuLoad.o")
      else
        objects+=("$out/PmuSequence.o")
      fi
      for unit in "${units[@]}"; do
        xcrun clang++ "${flags[@]}" "${opts[@]}" -DORCHARD_PMU_SEQUENCE -DORCHARD_PMU_PORT \
          -DORCHARD_NESTED_PORT -Ibuild/pascal-launch -fno-rtti -fno-exceptions -fapple-kext \
          -fstack-protector-strong -Wno-deprecated-declarations -Wframe-larger-than=1024 \
          -fstack-usage -c "gpu/gp106/$unit.cpp" -o "$out/$unit.o"
        objects+=("$out/$unit.o")
      done
      xcrun ld -r -arch x86_64 -platform_version macos 15.2 15.2 "${objects[@]}" -o "$trace"
      if $nested_post; then mode=$1; fi
      python3 -B tools/gp106_imports.py "${mode%-tsan}-build" "$trace"
      echo "Separate nested port object: $out"
      extra+=(--port-headers "$out/probe")
    fi
    echo "Separate nested object: $out"
    python3 -B tools/check_gp106_nested.py "$sanitizer" "${extra[@]}" "${@:2}"
    exit 0
    ;;
  power-visit)
    python3 tools/build_pascal_launch.py
    probe_headers
    opts=(-std=c++17 -Wall -Wextra -Werror -Ibuild/pascal-launch -DORCHARD_CAPACITY_ONLY
          -DORCHARD_INVENTORY_ONLY -DORCHARD_BOARD_WINDOW -DORCHARD_BOOT_LIMITS
          -DORCHARD_PMU_WINDOW -DORCHARD_BOARD_AUDIT -DORCHARD_POWER_DRAIN
          -DORCHARD_PMU_STATUS -DORCHARD_PMU_FENCED -DORCHARD_POWER_VISIT
          -DORCHARD_ENGINE_PATHS -DORCHARD_DOMAIN_LEASE -DORCHARD_HOST_SURVEY)
    for sanitizer in address,undefined thread; do
      xcrun clang++ "${opts[@]}" -I"$out/probe" -O1 -fsanitize="$sanitizer" -fno-sanitize-recover=all \
        tests/gp106_power_visit.cpp gpu/gp106/{FrameProbe,PowerVisit,PowerVisitService}.cpp -o "$out/visit-test"
      "$out/visit-test"
    done
    for source in FrameProbe PowerVisit PowerVisitService; do
      xcrun clang++ "${flags[@]}" "${opts[@]}" -fno-rtti -fno-exceptions -fapple-kext \
        -Wno-deprecated-declarations -Wframe-larger-than=1024 -fstack-usage \
        -c "gpu/gp106/$source.cpp" -o "$out/$source.o"
    done
    xcrun ld -r -arch x86_64 -platform_version macos 15.2 15.2 \
      "$out/FrameProbe.o" "$out/PowerVisit.o" "$out/PowerVisitService.o" -o "$out/PowerVisitDriver.o"
    python3 -B tools/gp106_imports.py power-visit-build "$out/PowerVisitDriver.o"
    printf 'Power visit kernel object only: %s. No driver loaded.\n' "$out"
    exit 0 ;;
  board-window|pmu-window|audit-window|pace-window|trailer-window|shape-window)
    if [[ $mode == trailer-window || $mode == shape-window ]]; then mode=pace-window; fi
    python3 tools/build_pascal_launch.py
    probe_headers
    opts=(-std=c++17 -Wall -Wextra -Werror -DORCHARD_CAPACITY_ONLY -DORCHARD_INVENTORY_ONLY
          -DORCHARD_BOARD_WINDOW -Ibuild/pascal-launch)
    if [[ $mode == pmu-window || $mode == audit-window || $mode == pace-window ]]; then
      opts+=(-DORCHARD_BOOT_LIMITS -DORCHARD_PMU_WINDOW)
      if [[ $mode != pmu-window ]]; then opts+=(-DORCHARD_BOARD_AUDIT); fi
      if [[ $mode == pace-window ]]; then opts+=(-DORCHARD_ROM_PASSES); fi
      if [[ $1 == trailer-window || $1 == shape-window ]]; then
        opts+=(-DORCHARD_BOARD_OWNER -DORCHARD_BOARD_MIRROR -DORCHARD_BOARD_SPAN
               -DORCHARD_BOARD_PROOF -DORCHARD_BOARD_STEP -DORCHARD_BOARD_BRIDGE -DORCHARD_BOARD_TRAILER)
        if [[ $1 == shape-window ]]; then opts+=(-DORCHARD_BOARD_SHAPE); fi
      fi
    fi
    xcrun clang++ "${opts[@]}" -I"$out/probe" -O1 -fsanitize=address,undefined \
      -fno-sanitize-recover=all tests/gp106_vbios.cpp \
      gpu/gp106/{Vbios,Devinit,FrameProbe,FrameArena}.cpp -o "$out/board-test"
    "$out/board-test"
    for source in FrameProbe FrameArena Vbios; do
      xcrun clang++ "${flags[@]}" "${opts[@]}" -fno-rtti -fno-exceptions -fapple-kext \
        -Wno-deprecated-declarations -Wframe-larger-than=1024 -fstack-usage \
        -c "gpu/gp106/$source.cpp" -o "$out/$source.o"
    done
    printf 'Board window kernel objects only: %s. No installed client or hardware access.\n' "$out"
    exit 0 ;;
  vbios|pmu-sequence|pmu-port|pmu-host|pmu-host-tsan|pmu-poll|pmu-poll-tsan|pmu-decode|pmu-decode-tsan)
    units=(Vbios Devinit)
    opts=(-std=c++17 -Wall -Wextra -Werror)
    if [[ $mode != vbios ]]; then
      units+=(PmuSequence)
      opts+=(-DORCHARD_PMU_SEQUENCE)
    fi
    host_opts=(-O1)
    if [[ $mode == pmu-port || $mode == pmu-host* || $mode == pmu-poll* || $mode == pmu-decode* ]]; then
      python3 tools/build_pascal_launch.py
      probe_headers
      units+=(PmuPort)
      opts+=(-DORCHARD_PMU_PORT -Ibuild/pascal-launch)
      host_opts+=(-I"$out/probe")
    fi
    if [[ $mode == pmu-host* ]]; then
      opts+=(-DORCHARD_PMU_HOST)
    elif [[ $mode == pmu-poll* || $mode == pmu-decode* ]]; then
      opts+=(-DORCHARD_PMU_POLL)
      if [[ $mode == pmu-decode* ]]; then opts+=(-DORCHARD_PMU_DECODE); fi
    fi
    if $post; then
      units+=(FrameProbe FrameArena)
      # The inventory reader now compares directly in the result structure.
      flags+=(-fstack-protector-strong)
      opts+=(-DORCHARD_PMU_POST -DORCHARD_CAPACITY_ONLY -DORCHARD_INVENTORY_ONLY -DORCHARD_ENGINE_PATHS)
      if $routes; then
        units+=(EngineRoute)
        opts+=(-DORCHARD_PMU_ROUTES -DORCHARD_ROUTE_PROBE)
      fi
    fi
    sources=()
    for source in "${units[@]}"; do sources+=("gpu/gp106/$source.cpp"); done
    if [[ $mode == *-tsan ]]; then
      xcrun clang++ "${opts[@]}" "${host_opts[@]}" -fsanitize=thread \
        tests/gp106_vbios.cpp "${sources[@]}" -o "$out/interrupt-test"
      "$out/interrupt-test" --interrupt-only
      exit 0
    fi
    xcrun clang++ "${opts[@]}" "${host_opts[@]}" -fsanitize=address,undefined \
      -fno-sanitize-recover=all tests/gp106_vbios.cpp "${sources[@]}" -o "$out/vbios-test"
    "$out/vbios-test"
    for source in "${units[@]}"; do
      xcrun clang++ "${flags[@]}" "${opts[@]}" -fno-rtti -fno-exceptions -fapple-kext \
        -Wno-deprecated-declarations -Wframe-larger-than=1024 -fstack-usage \
        -c "gpu/gp106/$source.cpp" -o "$out/$source.o"
      file "$out/$source.o"
    done
    if [[ $mode == pmu-port || $mode == pmu-host || $mode == pmu-poll || $mode == pmu-decode ]]; then
      trace="$out/PmuPortTrace.o"
      if [[ $mode == pmu-host ]]; then trace="$out/PmuHostTrace.o"; fi
      if [[ $mode == pmu-poll ]]; then trace="$out/PmuPollTrace.o"; fi
      if [[ $mode == pmu-decode ]]; then trace="$out/PmuDecodeTrace.o"; fi
      if $post; then trace="$out/PmuPostTrace.o"; fi
      if $routes; then trace="$out/PmuRoutesTrace.o"; fi
      objects=()
      for source in "${units[@]}"; do objects+=("$out/$source.o"); done
      xcrun ld -r -arch x86_64 -platform_version macos 15.2 15.2 \
        "${objects[@]}" -o "$trace"
      # A relocatable link can leave a file-local vtable unresolved.
      undefined=$(xcrun nm -ju "$trace")
      if [[ $undefined == *7orchard6pascal* ]]; then
        echo "Unresolved Pascal method or vtable in the PPWR object." >&2
        exit 1
      fi
      file "$trace"
    fi
    exit 0 ;;
  route)
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
      -fno-sanitize-recover=all tests/gp106_route.cpp gpu/gp106/EngineRoute.cpp -o "$out/route-test"
    "$out/route-test"
    xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
      -Wframe-larger-than=2048 -c gpu/gp106/EngineRoute.cpp -o "$out/EngineRoute.o"
    file "$out/EngineRoute.o"
    python3 tools/build_pascal_launch.py
    probe_headers
    route_flags=(-std=c++17 -Wall -Wextra -Werror -Ibuild/pascal-launch -DORCHARD_ROUTE_PROBE)
    xcrun clang++ "${route_flags[@]}" -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
      -I"$out/probe" -Wl,-dead_strip tests/gp106_route_probe.cpp \
      gpu/gp106/{FrameProbe,FrameArena,EngineRoute,GrDistribution,GrContext}.cpp -o "$out/route-probe-test"
    "$out/route-probe-test"
    xcrun clang++ "${flags[@]}" "${route_flags[@]}" -fno-rtti -fno-exceptions -fapple-kext \
      -Wframe-larger-than=2048 -Wno-deprecated-declarations -c gpu/gp106/FrameProbe.cpp -o "$out/RouteProbe.o"
    file "$out/RouteProbe.o"
    exit 0 ;;
  audit-word)
    # Separate from the pinned audit extension. No module or personality.
    python3 tools/build_pascal_launch.py
    opts=(-std=c++17 -Wall -Wextra -Werror -Ibuild/pascal-launch
          -DORCHARD_CAPACITY_ONLY -DORCHARD_INVENTORY_ONLY -DORCHARD_ENGINE_PATHS
          -DORCHARD_POWER_DRAIN -DORCHARD_DOMAIN_LEASE -DORCHARD_HOST_SURVEY
          -DORCHARD_BOARD_WINDOW -DORCHARD_BOARD_AUDIT -DORCHARD_BOOT_LIMITS
          -DORCHARD_PMU_WINDOW -DORCHARD_WORD_REVIEW)
    for sanitizer in address,undefined thread; do
      xcrun clang++ "${opts[@]}" -O1 -fsanitize="$sanitizer" -fno-sanitize-recover=all \
        tests/gp106_word.cpp -o "$out/word-test"
      "$out/word-test"
      xcrun clang++ "${opts[@]}" -O1 -fsanitize="$sanitizer" -fno-sanitize-recover=all \
        tests/gp106_capacity.cpp gpu/gp106/FrameArena.cpp -o "$out/word-capacity-test"
      "$out/word-capacity-test"
    done
    objects=()
    for unit in OrchardGP106Qualification TrainingMemory FrameArena FrameProbe HostControls HostSurvey Vbios; do
      xcrun clang++ "${flags[@]}" "${opts[@]}" -fno-rtti -fno-exceptions -fapple-kext \
        -Wframe-larger-than=2048 -Wno-deprecated-declarations -fstack-usage \
        -c "gpu/gp106/$unit.cpp" -o "$out/$unit.o"
      objects+=("$out/$unit.o")
    done
    trace="$out/WordReview.o"
    xcrun ld -r -arch x86_64 -platform_version macos 15.2 15.2 "${objects[@]}" -o "$trace"
    python3 -B tools/gp106_imports.py audit-word-build "$trace"
    file "$trace"
    exit 0 ;;
  cold-copy|cold-copy-tsan|cold-job|cold-job-tsan|cold-data|cold-data-tsan|cold-bank|cold-bank-tsan|cold-open|cold-open-tsan|cold-watch|cold-watch-tsan)
    python3 tools/build_pascal_launch.py
    probe_headers
    dma_headers
    # Both owners must agree on the layout and vtable of the MMIO fence.
    # Never combine the two standalone relocatable objects.
    opts=(-std=c++17 -Wall -Wextra -Werror -Ibuild/pascal-launch
          -DORCHARD_COLD_COPY -DORCHARD_COPY_CARD -DORCHARD_ROUTE_PROBE -DORCHARD_ENGINE_PATHS
          -DORCHARD_PMU_SEQUENCE -DORCHARD_PMU_PORT -DORCHARD_PMU_POLL -DORCHARD_PMU_DECODE -DORCHARD_PMU_POST)
    units=(HostControls CopyMemory CopyTrial CopyQueue CopyWindow CopyCard CopySession CopyProvider
           FifoPort ChannelSteps EngineRoute FrameProbe FrameArena
           Vbios Devinit PmuSequence PmuPort)
    sources=()
    for unit in "${units[@]}"; do sources+=("gpu/gp106/$unit.cpp"); done
    sanitizer=address,undefined
    if [[ $mode == *-tsan ]]; then sanitizer=thread; fi
    trace="$out/ColdCopy.o"
    if [[ $mode != cold-copy* ]]; then
      opts+=(-DORCHARD_COLD_JOB)
      trace="$out/ColdJob.o"
    fi
    if [[ $mode == cold-data* || $mode == cold-bank* || $mode == cold-open* || $mode == cold-watch* ]]; then
      opts+=(-DORCHARD_DMEM_WORDS)
      trace="$out/ColdData.o"
    fi
    if [[ $mode == cold-bank* || $mode == cold-open* || $mode == cold-watch* ]]; then
      opts+=(-DORCHARD_COLD_BANK)
      # The generated host ROM is never used by the kernel object.
      units+=(BankCatalog)
      trace="$out/ColdBank.o"
    fi
    if [[ $mode == cold-open* || $mode == cold-watch* ]]; then
      opts+=(-DORCHARD_COLD_OPEN)
      trace="$out/ColdOpen.o"
    fi
    if [[ $mode == cold-watch* ]]; then
      opts+=(-DORCHARD_COLD_WATCH)
      trace="$out/ColdWatch.o"
      if $cold_service; then
        opts+=(-DORCHARD_COLD_SERVICE)
        units+=(ColdService)
        sources+=(gpu/gp106/ColdService.cpp)
        trace="$out/ColdServiceDriver.o"
        if $cold_surface; then
          opts+=(-DORCHARD_COLD_SURFACE)
          trace="$out/ColdSurfaceDriver.o"
          if $nested_copy; then
            opts+=(-DORCHARD_GP106_NESTED -DORCHARD_NESTED_PORT -DORCHARD_NESTED_POLL
                   -DORCHARD_NESTED_DECODE -DORCHARD_NESTED_POST -DORCHARD_NESTED_LOAD
                   -DORCHARD_NESTED_COPY)
            trace="$out/NestedCopy.o"
          fi
        fi
      fi
    fi
    xcrun clang++ "${opts[@]}" -O1 -fsanitize="$sanitizer" -fno-sanitize-recover=all \
      -I"$out/probe" -I"$out/fixture" -iquote tests -Wl,-dead_strip \
      tests/gp106_vbios.cpp tests/gp106_copy_window.cpp "${sources[@]}" -o "$out/cold-copy-test"
    if $nested_copy; then
      "$out/cold-copy-test" --nested
      "$out/cold-copy-test" --nested-copy
      "$out/cold-copy-test" --nested-fixture | python3 -B tests/gp106_saved.py --nested
    else
      "$out/cold-copy-test" --cold-copy
      if $cold_surface; then
        "$out/cold-copy-test" --surface-fixture | python3 -B tests/gp106_saved.py
      fi
    fi
    objects=()
    for unit in "${units[@]}"; do
      extra=()
      if [[ $unit == FrameArena ]]; then extra+=(-DORCHARD_CAPACITY_ONLY); fi
      xcrun clang++ "${flags[@]}" "${opts[@]}" ${extra[@]+"${extra[@]}"} -fno-rtti -fno-exceptions -fapple-kext -fstack-protector-strong \
        -Wframe-larger-than=1024 -Wno-deprecated-declarations -fstack-usage \
        -c "gpu/gp106/$unit.cpp" -o "$out/$unit.o"
      objects+=("$out/$unit.o")
    done
    xcrun ld -r -arch x86_64 -platform_version macos 15.2 15.2 "${objects[@]}" -o "$trace"
    imports=$(xcrun nm -ju "$trace")
    if [[ -z "$imports" || "$imports" == *orchard* ]]; then
      echo "Missing import table or unresolved cold-copy symbols" >&2
      exit 1
    fi
    if $nested_copy; then
      python3 -B tools/gp106_imports.py nested-copy-build "$trace"
    elif $cold_surface; then
      python3 -B tools/gp106_imports.py cold-surface-build "$trace"
    elif $cold_service; then
      python3 -B tools/gp106_imports.py cold-service-build "$trace"
    fi
    file "$trace"
    exit 0 ;;
  copy|copy-tsan)
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
      -fno-sanitize-recover=all tests/gp106_copy.cpp gpu/gp106/CopyTrial.cpp -o "$out/copy-test"
    "$out/copy-test"
    xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
      -Wframe-larger-than=2048 -c gpu/gp106/CopyTrial.cpp -o "$out/CopyTrial.o"
    file "$out/CopyTrial.o"
    python3 tools/build_pascal_launch.py
    probe_headers
    dma_headers
    copy_flags=(-std=c++17 -Wall -Wextra -Werror -Ibuild/pascal-launch -DORCHARD_ROUTE_PROBE -DORCHARD_COPY_CARD)
    sanitizer=address,undefined
    if [[ $1 == copy-tsan ]]; then sanitizer=thread; fi
    xcrun clang++ "${copy_flags[@]}" -O1 -fsanitize="$sanitizer" -fno-sanitize-recover=all \
      -I"$out/probe" -I"$out/fixture" -iquote tests -Wl,-dead_strip tests/gp106_copy_{memory,queue,window}.cpp \
      gpu/gp106/{HostControls,CopyMemory,CopyTrial,CopyQueue,CopyWindow,CopyCard,CopySession,CopyProvider,FifoPort,ChannelSteps,EngineRoute,FrameProbe,FrameArena,GrDistribution,GrContext}.cpp \
      -o "$out/copy-memory-test"
    "$out/copy-memory-test"
    for unit in HostControls CopyMemory CopyQueue CopyWindow CopyCard CopySession CopyProvider FifoPort ChannelSteps EngineRoute FrameProbe; do
      xcrun clang++ "${flags[@]}" "${copy_flags[@]}" -fno-rtti -fno-exceptions -fapple-kext \
        -Wframe-larger-than=2048 -Wno-deprecated-declarations -c "gpu/gp106/$unit.cpp" -o "$out/$unit.o"
      file "$out/$unit.o"
    done
    xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
      -Wframe-larger-than=2048 -DORCHARD_CAPACITY_ONLY -Ibuild/pascal-launch \
      -c gpu/gp106/FrameArena.cpp -o "$out/FrameSize.o"
    xcrun ld -r -arch x86_64 -platform_version macos 15.2 15.2 \
      "$out"/{CopyTrial,HostControls,CopyMemory,CopyQueue,CopyWindow,CopyCard,CopySession,CopyProvider,FifoPort,ChannelSteps,EngineRoute,FrameProbe,FrameSize}.o \
      -o "$out/CopyPreflight.o"
    file "$out/CopyPreflight.o"
    imports=$(xcrun nm -ju "$out/CopyPreflight.o")
    if [[ -z "$imports" || "$imports" == *orchard* ]]; then
      echo "missing import table or unresolved Orchard copy symbols" >&2
      exit 1
    fi
    exit 0 ;;
  acr-memory|falcon-boot|falcon-window|graphics-window|bound-window|queue-window|training-window|upload-window|sync-window|ports-window|resident-window|device-window|card-window|instance-window|record-window)
    target=$mode
    if [[ $mode == device-window || $mode == card-window || $mode == instance-window || $mode == record-window ]]; then mode=resident-window; fi
    python3 tools/build_pascal_launch.py
    acr_objects=()
    common=(AcrSpace FirmwareBank Sec2Exchange Sec2Transport FecsExchange FrameArena
            GrContext GrDistribution GrWorkspace ChannelImage ChannelTrace)
    if [[ $mode == *-window ]]; then
      option=(-DORCHARD_FALCON_BOOT -DORCHARD_FALCON_WINDOW)
      object=FalconWindowTrace
      units=(FalconWindow FalconBoot EngineRoute "${common[@]}")
      if [[ $mode != falcon-window ]]; then
        option+=(-DORCHARD_FECS_WINDOW)
        object=GraphicsWindowTrace
        units+=(GraphicsWindow FirstSpace)
      fi
      if [[ $mode == bound-window || $mode == queue-window || $mode == training-window || $mode == upload-window || $mode == sync-window || $mode == ports-window || $mode == resident-window ]]; then
        option+=(-DORCHARD_BOUND_WINDOW)
        object=BoundWindowTrace
        units+=(BoundWindow GrProgram GrBound)
      fi
      if [[ $mode == queue-window || $mode == training-window || $mode == upload-window || $mode == sync-window || $mode == ports-window || $mode == resident-window ]]; then
        option+=(-DORCHARD_QUEUE_WINDOW)
        object=QueueWindowTrace
        units+=(QueueWindow TrainingMemory QueueBacking)
      fi
      if [[ $mode == training-window || $mode == upload-window || $mode == sync-window || $mode == ports-window || $mode == resident-window ]]; then
        option+=(-DORCHARD_TRAINING_WINDOW)
        object=TrainingWindowTrace
        units+=(TrainingWindow TrainingRun QueueControl UserdPort Runlist ChannelSteps ScheduledEngine
                FifoPort UserdWindow)
      fi
      if [[ $mode == upload-window || $mode == sync-window || $mode == ports-window || $mode == resident-window ]]; then
        option+=(-DORCHARD_UPLOAD_WINDOW)
        object=UploadWindowTrace
        if [[ $mode == sync-window || $mode == ports-window || $mode == resident-window ]]; then
          option+=(-DORCHARD_UPLOAD_SYNC)
          object=SyncWindowTrace
          if [[ $mode == ports-window || $mode == resident-window ]]; then
            option+=(-DORCHARD_UPLOAD_PORT)
            object=PortsWindowTrace
            if [[ $mode == resident-window ]]; then
              option+=(-DORCHARD_RESIDENT_WINDOW)
              object=ResidentWindowTrace
              if [[ $target == device-window || $target == card-window || $target == instance-window || $target == record-window ]]; then
                option+=(-DORCHARD_DEVICE_WINDOW)
                object=DeviceWindowTrace
                if [[ $target == card-window || $target == instance-window || $target == record-window ]]; then
                  option+=(-DORCHARD_CARD_WINDOW)
                  units=(CardWindow "${units[@]}")
                  object=CardWindowTrace
                  if [[ $target == instance-window || $target == record-window ]]; then
                    option+=(-DORCHARD_INSTANCE_WINDOW)
                    object=InstanceWindowTrace
                    if [[ $target == record-window ]]; then
                      option+=(-DORCHARD_RECORD_WINDOW)
                      object=RecordWindowTrace
                    fi
                  fi
                fi
              fi
            fi
          fi
        fi
      fi
    elif [[ $mode == falcon-boot ]]; then
      option=(-DORCHARD_FALCON_BOOT)
      object=FalconBootTrace
      units=(FalconBoot "${common[@]}")
    else
      option=(-DORCHARD_ACR_DMA)
      object=AcrPreflight
      units=(AcrMemory "${common[@]}" TrainingMemory QueueBacking)
    fi
    for unit in "${units[@]}"; do
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Wno-deprecated-declarations "${option[@]}" -Ibuild/pascal-launch \
        -c "gpu/gp106/$unit.cpp" -o "$out/$unit.o"
      acr_objects+=("$out/$unit.o")
    done
    xcrun ld -r -arch x86_64 -platform_version macos 15.2 15.2 \
      "${acr_objects[@]}" -o "$out/$object.o"
    file "$out/$object.o"
    imports=$(xcrun nm -ju "$out/$object.o")
    if [[ -z "$imports" || "$imports" == *orchard* ]]; then
      echo "missing import table or unresolved Orchard firmware symbols" >&2
      exit 1
    fi
    echo "Relocatable object only. No boot driver, firmware files, device mapping or submission."
    exit 0 ;;
  firmware)
    xcrun clang++ -std=c++11 -Wall -Wextra -Werror tests/gp106_firmware.cpp gpu/gp106/FirmwareBank.cpp -o "$out/firmware-test"
    "$out/firmware-test"
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror tests/gp106_sec2.cpp gpu/gp106/Sec2Exchange.cpp -o "$out/sec2-test"
    "$out/sec2-test"
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fno-omit-frame-pointer \
      -fsanitize=address,undefined -fno-sanitize-recover=all tests/gp106_transport.cpp \
      gpu/gp106/{Sec2Exchange,Sec2Transport}.cpp -o "$out/transport-test"
    "$out/transport-test"
    for unit in FirmwareBank Sec2Exchange Sec2Transport GrProgram; do
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -c "gpu/gp106/$unit.cpp" -o "$out/$unit.o"
      file "$out/$unit.o"
    done
    echo 'Firmware and queue tests passed. Kernel objects only, no firmware files, GPU or PCI access.'
    exit 0 ;;
  identity) name=OrchardGP106Identity; source=gpu/gp106/OrchardGP106.cpp; test=tests/gp106_identity.cpp; define=() ;;
  aperture) name=OrchardGP106Aperture; source=gpu/gp106/OrchardGP106Aperture.cpp; test=tests/gp106_aperture.cpp; define=(-DORCHARD_APERTURE) ;;
  memory|mapper|qualification|capacity|inventory|board|paths)
    python3 tools/build_pascal_launch.py
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -Ibuild/pascal-launch tests/gp106_training_vm.cpp -o "$out/vm-test"
    "$out/vm-test"
    dma_headers
    if [[ $1 == memory ]]; then
      xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -Ibuild/pascal-launch \
        -fsanitize=address,undefined -fno-sanitize-recover=all \
        tests/gp106_channel.cpp gpu/gp106/ChannelImage.cpp gpu/gp106/ChannelTrace.cpp -o "$out/channel-test"
      "$out/channel-test"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Ibuild/pascal-launch -c gpu/gp106/ChannelImage.cpp -o "$out/ChannelImage.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Ibuild/pascal-launch -c gpu/gp106/ChannelTrace.cpp -o "$out/ChannelTrace.o"
      gr_sources=(gpu/gp106/{GrContext,GrDistribution,GrWorkspace,ChannelImage,ChannelTrace}.cpp)
      host_flags=(-std=c++17 -Wall -Wextra -Werror -O1 -Ibuild/pascal-launch
                  -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
      probe_headers
      xcrun clang++ "${host_flags[@]}" -I"$out/probe" -Wl,-dead_strip tests/gp106_probe.cpp \
        gpu/gp106/{FrameProbe,FrameArena,GrDistribution,GrContext}.cpp -o "$out/probe-test"
      "$out/probe-test"
      xcrun clang++ "${host_flags[@]}" tests/gp106_context.cpp tests/gp106_workspace.cpp \
        "${gr_sources[@]}" -o "$out/gr-context-test"
      "$out/gr-context-test"
      xcrun clang++ "${host_flags[@]}" -DORCHARD_SEC2_FECS -DORCHARD_ACR_SPACE tests/gp106_transport.cpp \
        gpu/gp106/{Sec2Exchange,Sec2Transport,FecsExchange,AcrSpace,FrameArena}.cpp \
        "${gr_sources[@]}" -o "$out/transport-test"
      "$out/transport-test"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Ibuild/pascal-launch -c gpu/gp106/AcrSpace.cpp -o "$out/AcrSpace.o"
      file "$out/AcrSpace.o"
      xcrun clang++ "${host_flags[@]}" -DORCHARD_QUEUE_TEST -iquote tests -I"$out/fixture" -I"$out/probe" \
        tests/gp106_{fecs,queue}.cpp gpu/gp106/{FecsExchange,Sec2Exchange,FrameArena,FirstSpace,FrameProbe}.cpp \
        gpu/gp106/{QueueBacking,QueueControl,UserdPort,Runlist,ChannelSteps,ScheduledEngine,FifoPort,UserdWindow,TrainingMemory,TrainingRun}.cpp \
        "${gr_sources[@]}" -o "$out/fecs-test"
      "$out/fecs-test"
      xcrun clang++ "${host_flags[@]}" tests/gp106_distribution.cpp gpu/gp106/GrContext.cpp gpu/gp106/GrDistribution.cpp \
        -o "$out/distribution-test"
      "$out/distribution-test"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Ibuild/pascal-launch -c gpu/gp106/GrContext.cpp -o "$out/GrContext.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Ibuild/pascal-launch -c gpu/gp106/GrWorkspace.cpp -o "$out/GrWorkspace.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Ibuild/pascal-launch -c gpu/gp106/GrDistribution.cpp -o "$out/GrDistribution.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Ibuild/pascal-launch -c gpu/gp106/GrBound.cpp -o "$out/GrBound.o"
      file "$out/ChannelImage.o" "$out/ChannelTrace.o" "$out/GrContext.o" "$out/GrWorkspace.o" "$out/GrDistribution.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Ibuild/pascal-launch -c gpu/gp106/FecsExchange.cpp -o "$out/FecsExchange.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Wno-deprecated-declarations -Ibuild/pascal-launch \
        -c gpu/gp106/QueueBacking.cpp -o "$out/QueueBacking.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Wno-deprecated-declarations -Ibuild/pascal-launch \
        -c gpu/gp106/QueueControl.cpp -o "$out/QueueControl.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Wno-deprecated-declarations -Ibuild/pascal-launch \
        -c gpu/gp106/UserdPort.cpp -o "$out/UserdPort.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Wno-deprecated-declarations -Ibuild/pascal-launch \
        -c gpu/gp106/Runlist.cpp -o "$out/Runlist.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Ibuild/pascal-launch -c gpu/gp106/ChannelSteps.cpp -o "$out/ChannelSteps.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Wno-deprecated-declarations -Ibuild/pascal-launch \
        -c gpu/gp106/ScheduledEngine.cpp -o "$out/ScheduledEngine.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Ibuild/pascal-launch -c gpu/gp106/FifoPort.cpp -o "$out/FifoPort.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Ibuild/pascal-launch -c gpu/gp106/UserdWindow.cpp -o "$out/UserdWindow.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Ibuild/pascal-launch -c gpu/gp106/FrameArena.cpp -o "$out/FrameArena.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Ibuild/pascal-launch -c gpu/gp106/FirstSpace.cpp -o "$out/FirstSpace.o"
      xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
        -Wframe-larger-than=2048 -Wno-deprecated-declarations -Ibuild/pascal-launch \
        -c gpu/gp106/FrameProbe.cpp -o "$out/FrameProbe.o"
      file "$out/FecsExchange.o" "$out/QueueBacking.o" "$out/QueueControl.o" "$out/UserdPort.o" "$out/Runlist.o" \
        "$out/ChannelSteps.o" "$out/ScheduledEngine.o" "$out/FifoPort.o" "$out/UserdWindow.o" "$out/FrameArena.o" \
        "$out/FirstSpace.o" "$out/FrameProbe.o" "$out/GrBound.o"
    fi
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -iquote tests -I"$out/fixture" -Ibuild/pascal-launch \
      -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer \
      tests/gp106_training_memory.cpp gpu/gp106/TrainingMemory.cpp gpu/gp106/TrainingRun.cpp -o "$out/memory-test"
    "$out/memory-test"
    xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
      -Wno-deprecated-declarations -Ibuild/pascal-launch -c gpu/gp106/TrainingMemory.cpp -o "$out/TrainingMemory.o"
    xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror \
      -Wno-deprecated-declarations -Ibuild/pascal-launch -c gpu/gp106/TrainingRun.cpp -o "$out/TrainingRun.o"
    file "$out/TrainingMemory.o" "$out/TrainingRun.o"
    if [[ $1 == memory ]]; then
      echo 'Training VM host tests passed; built kernel objects only. No device mapping or submission.'
      exit 0
    fi
    extra+=("$out/TrainingMemory.o")
    if [[ $1 == qualification || $1 == capacity || $1 == inventory || $1 == board || $1 == paths ]]; then
      name=OrchardGP106Qualification; source=gpu/gp106/OrchardGP106Qualification.cpp
      test=tests/gp106_mapper_trial.cpp; define=(-DORCHARD_QUALIFICATION)
      objc=(-fobjc-arc -Wall -Wextra -Werror -O2 -Wl,-reproducible -framework Foundation)
      if [[ $1 == capacity || $1 == inventory || $1 == board || $1 == paths ]]; then
        units=(FrameArena FrameProbe)
        opts=(-DORCHARD_CAPACITY_ONLY -Ibuild/pascal-launch)
        objc+=(-DORCHARD_CAPACITY_ONLY)
        if [[ $1 == inventory || $1 == board || $1 == paths ]]; then
          opts+=(-DORCHARD_INVENTORY_ONLY)
          objc+=(-DORCHARD_INVENTORY_ONLY)
          probe_headers
          sources=(gpu/gp106/{FrameProbe,FrameArena}.cpp)
          if [[ $1 == board || $1 == paths ]]; then
            if [[ $1 == paths ]]; then
              opts+=(-DORCHARD_ENGINE_PATHS)
              objc+=(-DORCHARD_ENGINE_PATHS)
              if [[ $mode == drain || $domain == true ]]; then
                opts+=(-DORCHARD_POWER_DRAIN)
                objc+=(-DORCHARD_POWER_DRAIN)
                if [[ $domain == true ]]; then
                  flags+=(-DORCHARD_DOMAIN_LEASE)
                  objc+=(-DORCHARD_DOMAIN_LEASE)
                  if [[ $host == true ]]; then
                    if [[ $mode == sizing || $mode == pmu ]]; then
                      opts+=(-DORCHARD_BOOT_LIMITS)
                      objc+=(-DORCHARD_BOOT_LIMITS)
                      if [[ $mode == pmu ]]; then
                        opts+=(-DORCHARD_PMU_WINDOW)
                        objc+=(-DORCHARD_PMU_WINDOW)
                        if [[ $audit == true ]]; then
                          opts+=(-DORCHARD_BOARD_AUDIT)
                          objc+=(-DORCHARD_BOARD_AUDIT)
                          if [[ $pace == true ]]; then opts+=(-DORCHARD_ROM_PASSES); fi
                          if [[ $owner == true ]]; then opts+=(-DORCHARD_BOARD_OWNER); fi
                          if [[ $mirror == true ]]; then opts+=(-DORCHARD_BOARD_MIRROR); fi
                          if [[ $span == true ]]; then opts+=(-DORCHARD_BOARD_SPAN); fi
                          if [[ $proof == true ]]; then opts+=(-DORCHARD_BOARD_PROOF); fi
                          if [[ $step == true ]]; then opts+=(-DORCHARD_BOARD_STEP); fi
                          if [[ $bridge == true ]]; then opts+=(-DORCHARD_BOARD_BRIDGE); fi
                          if [[ $dock == true ]]; then opts+=(-DORCHARD_BOARD_TRAILER); fi
                          if [[ $one == true ]]; then opts+=(-DORCHARD_BOARD_SHAPE); fi
                          if [[ $capture == true ]]; then
                            opts+=(-DORCHARD_BOARD_CAPTURE)
                            objc+=(-DORCHARD_BOARD_CAPTURE)
                          fi
                        fi
                      fi
                    fi
                    flags+=(-DORCHARD_HOST_SURVEY)
                    objc+=(-DORCHARD_HOST_SURVEY)
                    units+=(HostControls HostSurvey)
                    for sanitizer in address,undefined thread; do
                      if [[ $capture == true ]]; then
                        xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize="$sanitizer" \
                          -fno-sanitize-recover=all tests/gp106_capture.cpp -o "$out/capture-test"
                        "$out/capture-test"
                      fi
                      xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize="$sanitizer" \
                        -fno-sanitize-recover=all -DORCHARD_HOST_SURVEY -DORCHARD_COPY_CARD \
                        -I"$out/fixture" -I"$out/probe" -iquote tests tests/gp106_host_survey.cpp \
                        gpu/gp106/{HostControls,HostSurvey}.cpp -o "$out/host-survey-test"
                      "$out/host-survey-test"
                    done
                  fi
                fi
              fi
            fi
            opts+=(-DORCHARD_BOARD_WINDOW)
            objc+=(-DORCHARD_BOARD_WINDOW)
            if [[ $status_only == true ]]; then
              flags+=(-DORCHARD_PMU_STATUS)
              objc+=(-DORCHARD_PMU_STATUS)
              status_opts=(-DORCHARD_PMU_STATUS)
              if [[ $fenced == true ]]; then
                flags+=(-DORCHARD_PMU_FENCED)
                status_opts+=(-DORCHARD_PMU_FENCED)
              fi
              if [[ $settle == true ]]; then
                flags+=(-DORCHARD_PMU_SETTLE)
                status_opts+=(-DORCHARD_PMU_SETTLE)
                objc+=(-DORCHARD_PMU_SETTLE)
              fi
              if [[ $limits == true ]]; then
                flags+=(-DORCHARD_PMU_LIMITS)
                status_opts+=(-DORCHARD_PMU_LIMITS)
                objc+=(-DORCHARD_PMU_LIMITS)
              fi
              if [[ $lines == true ]]; then
                flags+=(-DORCHARD_PMU_LINES)
                status_opts+=(-DORCHARD_PMU_LINES)
                objc+=(-DORCHARD_PMU_LINES)
              fi
              for sanitizer in address,undefined thread; do
                xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize="$sanitizer" \
                  -fno-sanitize-recover=all "${opts[@]}" "${status_opts[@]}" -I"$out/probe" \
                  tests/gp106_status.cpp gpu/gp106/{FrameProbe,FrameArena}.cpp -o "$out/status-test"
                "$out/status-test"
                if [[ $fenced == true ]]; then
                  xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize="$sanitizer" \
                    -fno-sanitize-recover=all "${opts[@]}" "${status_opts[@]}" -I"$out/probe" \
                    tests/gp106_inventory.cpp gpu/gp106/{FrameProbe,FrameArena}.cpp -o "$out/fenced-test"
                  "$out/fenced-test"
                  xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize="$sanitizer" \
                    -fno-sanitize-recover=all "${opts[@]}" "${status_opts[@]}" -I"$out/probe" \
                    tests/gp106_identity_fence.cpp -o "$out/identity-fence-test"
                  "$out/identity-fence-test"
                fi
              done
            else
              units+=(Vbios)
            fi
            sources+=(gpu/gp106/Vbios.cpp)
            flags+=(-fstack-usage)
            xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
              -fno-sanitize-recover=all "${opts[@]}" -I"$out/probe" tests/gp106_vbios.cpp \
              gpu/gp106/{Vbios,Devinit,FrameProbe,FrameArena}.cpp -o "$out/board-test"
            "$out/board-test"
          fi
          xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
            -fno-sanitize-recover=all "${opts[@]}" -I"$out/probe" tests/gp106_inventory.cpp \
            "${sources[@]}" -o "$out/inventory-test"
          "$out/inventory-test"
        fi
        flags+=("${opts[@]}" -Wframe-larger-than=2048)
        if [[ $domain == true ]]; then opts+=(-DORCHARD_DOMAIN_LEASE); fi
        xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
          -fno-sanitize-recover=all "${opts[@]}" tests/gp106_capacity.cpp gpu/gp106/FrameArena.cpp \
          -o "$out/capacity-test"
        "$out/capacity-test"
        for unit in "${units[@]}"; do
          xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext \
            -Wall -Wextra -Werror -Wno-deprecated-declarations -c "gpu/gp106/$unit.cpp" -o "$out/$unit.o"
          extra+=("$out/$unit.o")
        done
      fi
      xcrun clang "${objc[@]}" -framework IOKit tests/gp106_report.m -o "$out/report-test"
      "$out/report-test"
      if [[ $status_only == true ]]; then
        xcrun clang "${objc[@]}" -framework IOKit -framework CoreGraphics -framework SystemConfiguration \
          gpu/gp106/request_capture.m -o "$out/request-power"
      elif [[ $capture == true ]]; then
        xcrun clang "${objc[@]}" -framework IOKit -framework CoreGraphics -framework SystemConfiguration \
          gpu/gp106/request_capture.m -o "$out/request-capture"
      fi
      if [[ $status_only != true ]]; then
        xcrun clang "${objc[@]}" -framework IOKit -framework CoreGraphics -framework SystemConfiguration \
          gpu/gp106/request_qualification.m -o "$out/request-qualification"
      fi
      for case_name in aperture qualification physical; do
        xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
          -fno-sanitize-recover=all "tests/gp106_$case_name.cpp" -o "$out/$case_name-test"
        "$out/$case_name-test"
      done
    else
      xcrun clang -fobjc-arc -Wall -Wextra -Werror -O2 -Wl,-reproducible -framework Foundation -framework IOKit \
        gpu/gp106/request_memory.m -o "$out/request-memory"
      name=OrchardGP106MemoryTrial; source=gpu/gp106/OrchardGP106MemoryTrial.cpp
      test=tests/gp106_mapper_trial.cpp; define=(-DORCHARD_MEMORY_TRIAL)
    fi ;;
*) echo "Usage: $0 [identity|aperture|firmware|acr-memory|falcon-boot|falcon-window|graphics-window|bound-window|queue-window|training-window|upload-window|sync-window|ports-window|resident-window|device-window|card-window|instance-window|record-window|memory|mapper|qualification|capacity|inventory|board|paths|drain|lease|host-survey|sizing|pmu|audit|pace|owner|mirror|span|proof|step|bridge|dock|one|capture|power-state|power-fenced|power-settle|power-limits|power-lines|power-visit|audit-word|copy|copy-tsan|route|vbios|board-window|pmu-window|audit-window|pace-window|trailer-window|shape-window|nested|nested-tsan|nested-port|nested-port-tsan|nested-poll|nested-poll-tsan|nested-decode|nested-decode-tsan|nested-post|nested-post-tsan|nested-load|nested-load-tsan|nested-routes|nested-routes-tsan|nested-copy|nested-copy-tsan|pmu-sequence|pmu-port|pmu-host|pmu-host-tsan|pmu-poll|pmu-poll-tsan|pmu-decode|pmu-decode-tsan|pmu-post|pmu-post-tsan|pmu-routes|pmu-routes-tsan|cold-copy|cold-copy-tsan|cold-job|cold-job-tsan|cold-data|cold-data-tsan|cold-bank|cold-bank-tsan|cold-open|cold-open-tsan|cold-watch|cold-watch-tsan|cold-service|cold-service-tsan|cold-surface|cold-surface-tsan]" >&2; exit 2 ;;
esac
bundle="$out/$name.kext/Contents"
mkdir -p "$bundle/MacOS"
xcrun clang++ -std=c++17 -Wall -Wextra -Werror "$test" -o "$out/identity-test"
"$out/identity-test"
xcrun clang "${flags[@]}" ${define[@]+"${define[@]}"} -c gpu/gp106/Module.c -o "$out/module.o"
xcrun clang++ "${flags[@]}" -std=c++17 -fno-rtti -fno-exceptions -fapple-kext -Wall -Wextra -Werror -Wno-deprecated-declarations \
  -c "$source" -o "$out/probe.o"
xcrun clang++ -target x86_64-apple-macos15.2 -isysroot "$sdk" -nostdlib -Wl,-kext -Wl,-reproducible \
  "$out/module.o" "$out/probe.o" ${extra[@]+"${extra[@]}"} -lkmodc++ -lkmod -lcc_kext \
  -o "$bundle/MacOS/$name"
if [[ $name = OrchardGP106Identity ]]; then
  cp gpu/gp106/Info.plist "$bundle/"
elif [[ $name = OrchardGP106MemoryTrial ]]; then
  cp gpu/gp106/MemoryTrial.plist "$bundle/Info.plist"
elif [[ $name = OrchardGP106Qualification ]]; then
  cp gpu/gp106/Qualification.plist "$bundle/Info.plist"
  if [[ $1 == board || $1 == paths ]]; then
    plutil -insert 'IOKitPersonalities.Surface GP106 manual qualification.IOPropertyMatch.orchard,gp106-board-trial' \
      -data AQ== "$bundle/Info.plist"
    if [[ $1 == paths ]]; then
      plutil -insert 'IOKitPersonalities.Surface GP106 manual qualification.IOPropertyMatch.orchard,gp106-path-trial' \
        -data AQ== "$bundle/Info.plist"
      if [[ $mode == drain || $domain == true ]]; then
        plutil -insert 'IOKitPersonalities.Surface GP106 manual qualification.IOPropertyMatch.orchard,gp106-drain-trial' \
          -data AQ== "$bundle/Info.plist"
        if [[ $domain == true ]]; then
          plutil -insert 'IOKitPersonalities.Surface GP106 manual qualification.IOPropertyMatch.orchard,gp106-lease-trial' \
            -data AQ== "$bundle/Info.plist"
          if [[ $host == true ]]; then
            plutil -insert 'IOKitPersonalities.Surface GP106 manual qualification.IOPropertyMatch.orchard,gp106-host-trial' \
              -data AQ== "$bundle/Info.plist"
            if [[ $mode == sizing || $mode == pmu ]]; then
              plutil -insert 'IOKitPersonalities.Surface GP106 manual qualification.IOPropertyMatch.orchard,gp106-sizing-trial' \
                -data AQ== "$bundle/Info.plist"
              if [[ $mode == pmu ]]; then
                plutil -insert 'IOKitPersonalities.Surface GP106 manual qualification.IOPropertyMatch.orchard,gp106-pmu-trial' \
                  -data AQ== "$bundle/Info.plist"
                if [[ $audit == true ]]; then
                  plutil -insert 'IOKitPersonalities.Surface GP106 manual qualification.IOPropertyMatch.orchard,gp106-audit-trial' \
                    -data AQ== "$bundle/Info.plist"
                fi
              fi
            fi
          fi
        fi
      fi
    fi
  fi
else
  python3 tools/gp106_aperture.py --info "$bundle/Info.plist"
fi
plutil -lint "$bundle/Info.plist"
if [[ $name = OrchardGP106Qualification ]]; then
  if [[ $audit == true ]]; then mode=audit; fi
  if [[ $pace == true ]]; then mode=pace; fi
  if [[ $owner == true ]]; then mode=owner; fi
  if [[ $mirror == true ]]; then mode=mirror; fi
  if [[ $span == true ]]; then mode=span; fi
  if [[ $proof == true ]]; then mode=proof; fi
  if [[ $step == true ]]; then mode=step; fi
  if [[ $bridge == true ]]; then mode=bridge; fi
  if [[ $dock == true ]]; then mode=dock; fi
  if [[ $one == true ]]; then mode=one; fi
  if [[ $capture == true ]]; then mode=capture; fi
  if [[ $status_only == true ]]; then mode=power-state; fi
  if [[ $fenced == true ]]; then mode=power-fenced; fi
  if [[ $settle == true ]]; then mode=power-settle; fi
  if [[ $limits == true ]]; then mode=power-limits; fi
  if [[ $lines == true ]]; then mode=power-lines; fi
  python3 -B tools/gp106_imports.py "$mode" "${bundle%/Contents}"
fi
file "$bundle/MacOS/$name"
printf 'Host tests passed; built %s. Not installed or loaded.\n' "${bundle%/Contents}"
