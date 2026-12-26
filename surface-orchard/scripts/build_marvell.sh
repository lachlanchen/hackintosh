#!/bin/bash
# Build only. Never installs, loads a kext, or writes an EFI partition.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
upstream="$root/external/MarvellW8897"
revision=18c4ea50b2f759e08668e491bc1dc0b44eb89007
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
results="$root/results"
scratch_host=()
scratch_fault=()
verify_flags=()
mapper_flags=()
board=false
receipt=false
roles=false
lease=false
pmu=false
audit=false
mapped_handoff=false
mapped_owner=false
mapped_mirror=false
mapped_span=false
mapped_proof=false
mapped_step=false
mapped_bridge=false
mapped_dock=false
hotspot_test=false
if [[ ${1:-} == native-hotspot-test ]]; then
  [[ $# == 1 ]] || exit 2
  hotspot_test=true
  set -- native-recovery
fi
if [[ ${1:-} == native-board-dock ]]; then
  [[ $# == 1 ]] || exit 2
  mapped_dock=true
  set -- native-board-bridge
fi
if [[ ${1:-} == native-board-bridge ]]; then
  [[ $# == 1 ]] || exit 2
  mapped_bridge=true
  set -- native-board-step
fi
if [[ ${1:-} == native-board-step ]]; then
  [[ $# == 1 ]] || exit 2
  mapped_step=true
  set -- native-board-proof
fi
if [[ ${1:-} == native-board-proof ]]; then
  [[ $# == 1 ]] || exit 2
  mapped_proof=true
  set -- native-board-span
fi
if [[ ${1:-} == native-board-span ]]; then
  [[ $# == 1 ]] || exit 2
  mapped_span=true
  set -- native-board-mirror
fi
if [[ ${1:-} == native-board-mirror ]]; then
  [[ $# == 1 ]] || exit 2
  mapped_mirror=true
  set -- native-board-owner
fi
if [[ ${1:-} == native-board-owner ]]; then
  [[ $# == 1 ]] || exit 2
  mapped_owner=true
  set -- native-board-handoff
fi
if [[ ${1:-} == native-board-handoff ]]; then
  [[ $# == 1 ]] || exit 2
  mapped_handoff=true
  set -- native-board-audit
fi
if [[ ${1:-} == native-board-audit ]]; then
  [[ $# == 1 ]] || exit 2
  audit=true
  set -- native-board-pmu
fi
if [[ ${1:-} == native-board-pmu ]]; then
  [[ $# == 1 ]] || exit 2
  pmu=true
  set -- native-board-lease
fi
if [[ ${1:-} == native-board-lease ]]; then
  [[ $# == 1 ]] || exit 2
  lease=true
  set -- native-board-roles
fi
if [[ ${1:-} == native-board-roles ]]; then
  [[ $# == 1 ]] || exit 2
  roles=true
  set -- native-board-rx
fi
if [[ ${1:-} == native-board-rx ]]; then
  [[ $# == 1 ]] || exit 2
  receipt=true
  set -- native-board
fi
if [[ ${1:-} == native-board ]]; then
  [[ $# == 1 ]] || exit 2
  board=true
  set -- native-fusion
fi
case "${1:-baseline}" in
  baseline) ;;
  scan-list) results="$results/scan-list" ;;
  native|native-drain|native-join|native-personal|native-channel|native-session|native-recovery|native-toggle|native-compact|native-buffer|native-mapped|native-clock|native-fusion)
    results="$results/$1"
    if [[ $board == true ]]; then results="$root/results/native-board"; fi
    if [[ $receipt == true ]]; then results="$root/results/native-board-rx"; fi
    if [[ $roles == true ]]; then results="$root/results/native-board-roles"; fi
    if [[ $lease == true ]]; then results="$root/results/native-board-lease"; fi
    if [[ $pmu == true ]]; then results="$root/results/native-board-pmu"; fi
    if [[ $audit == true ]]; then results="$root/results/native-board-audit"; fi
    if [[ $mapped_handoff == true ]]; then results="$root/results/native-board-handoff"; fi
    if [[ $mapped_owner == true ]]; then results="$root/results/native-board-owner"; fi
    if [[ $mapped_mirror == true ]]; then results="$root/results/native-board-mirror"; fi
    if [[ $mapped_span == true ]]; then results="$root/results/native-board-span"; fi
    if [[ $mapped_proof == true ]]; then results="$root/results/native-board-proof"; fi
    if [[ $mapped_step == true ]]; then results="$root/results/native-board-step"; fi
    if [[ $mapped_bridge == true ]]; then results="$root/results/native-board-bridge"; fi
    if [[ $mapped_dock == true ]]; then results="$root/results/native-board-dock"; fi
    wcl="${ORCHARD_WCL_SRC:-$root/build/wcl-83c423ec}"
    wcl_revision=83c423ec5e9791d4f0a5a42cc97e98133642230a
    if [[ $(git -C "$wcl" rev-parse HEAD) != "$wcl_revision" ]]; then
      echo "Need laobamac/itlwm at $wcl_revision. See docs/NATIVE-WIFI.md." >&2
      exit 1
    fi
    wcl=$(git -C "$wcl" rev-parse --show-toplevel)
    ;;
  *) echo "Usage: $0 [baseline|scan-list|native|native-drain|native-join|native-personal|native-channel|native-session|native-recovery|native-hotspot-test|native-toggle|native-compact|native-buffer|native-mapped|native-clock|native-fusion|native-board|native-board-rx|native-board-roles|native-board-lease|native-board-pmu|native-board-audit|native-board-handoff|native-board-owner|native-board-mirror|native-board-span|native-board-proof|native-board-step|native-board-bridge|native-board-dock]" >&2; exit 2 ;;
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
args=(-project MarvellW8897.xcodeproj -scheme MarvellW8897Kext)
if [[ ${1:-baseline} == scan-list || ${1:-baseline} == native* ]]; then
  /usr/bin/patch -p1 < "$root/trials/scan-list.patch"
fi
if [[ ${1:-baseline} == native* ]]; then
  /usr/bin/patch -F 0 -p1 < "$root/trials/native.patch"
  mkdir wcl
  # Archive each header subtree locally. A full tree export can trigger a
  # promisor fetch of unrelated Intel firmware from sparse clones.
  git -c protocol.allow=never -C "$wcl" archive --prefix=include/Airport/ \
    "$wcl_revision:include/Airport" | tar -x -C wcl
  git -c protocol.allow=never -C "$wcl" archive --prefix=AirportItlwm/WCL/ \
    "$wcl_revision:AirportItlwm/WCL" WCL.hpp | tar -x -C wcl
  git -c protocol.allow=never -C "$wcl" show "$wcl_revision:LICENSE" > wcl/LICENSE
  /usr/bin/patch -F 0 -p1 < "$root/trials/native-command-status.patch"
  cp -R "$root/radio/native" orchard
  abi=()
  join_flags=()
  session=false
  channel=false
  personal=false
  join=false
  toggle=false
  recovery=false
  compact=false
  buffer=false
  if [[ $1 == native-mapped || $1 == native-clock || $1 == native-fusion ]]; then
    mapper_flags+=(--mapped)
    if [[ $1 == native-clock || $1 == native-fusion ]]; then mapper_flags+=(--clock); fi
    if [[ $1 == native-fusion ]]; then mapper_flags+=(--fusion); fi
    abi+=("${mapper_flags[@]}")
    buffer=true
  fi
  if [[ $1 == native-buffer ]]; then buffer=true; fi
  if [[ $1 == native-compact || $buffer == true ]]; then compact=true; fi
  if [[ $1 == native-toggle || $compact == true ]]; then toggle=true; fi
  if [[ $1 == native-recovery || $toggle == true ]]; then recovery=true; fi
  if [[ $1 == native-session || $recovery == true ]]; then session=true; fi
  if [[ $1 == native-channel || $session == true ]]; then channel=true; fi
  if [[ $1 == native-personal || $channel == true ]]; then personal=true; fi
  if [[ $1 == native-join || $personal == true ]]; then
    join=true
    abi+=(--join)
    join_flags+=(-DORCHARD_CONFIRM -DORCHARD_JOIN -DORCHARD_SINGLE_STATION)
  fi
  xcrun clang++ -target x86_64-apple-macos15.4 -mkernel -std=gnu++20 -nostdinc \
    -fno-exceptions -fno-rtti -DKERNEL -DKERNEL_PRIVATE -D__MAC_15_2=150200 \
    -D__IO80211_TARGET=150200 -DIO80211FAMILY_V2 -DAIRPORT_WCL -D__PRIVATE_SPI__ \
    -isystem MacKernelSDK/Headers -isystem wcl/include -isystem wcl/include/Airport \
    -include libkern/libkern.h -include IOKit/IOTypes.h -include machine/types.h \
    -Difnet_ctl_cmd_t=u_int32_t -fsyntax-only -x c++ -Wno-inconsistent-missing-override \
    -Xclang -ast-dump=json -Xclang -ast-dump-filter=IO80211InfraProtocol \
    wcl/include/Airport/Apple80211.h | python3 "$root/tools/native_wifi_abi.py" \
    orchard/NativeABI.inc --plist Contents/info.plist ${abi[@]+"${abi[@]}"}
  python3 "$root/tools/check_native_drain.py" "$source"
  /usr/bin/patch -F 0 -p1 < "$root/trials/native-drain.patch"
  /usr/bin/patch -F 0 -p1 < "$root/trials/native-scan.patch"
  if [[ $1 == native-drain ]]; then
    args+=('GCC_PREPROCESSOR_DEFINITIONS=$(inherited) ORCHARD_DRAIN_ONLY=1')
  elif [[ $join == true ]]; then
    cp "$root"/radio/join/*.inc orchard/
    cp "$root"/radio/peer/{PeerAddress,PeerCommand}.h nxp-mwifiex/mlan/
    for name in native-confirm native-start station-mac native-join; do
      /usr/bin/patch -F 0 -p1 < "$root/trials/$name.patch"
    done
    if [[ $personal == true ]]; then
      cp "$root/radio/personal/StationPolicy.inc" orchard/
      cp "$root/radio/personal/StationSecurity.h" nxp-mwifiex/mlan/
      /usr/bin/patch -F 0 -p1 < "$root/trials/native-personal.patch"
      join_flags+=(-DORCHARD_PERSONAL)
    fi
    if [[ $channel == true ]]; then
      cp "$root/radio/personal/StationChannel.h" nxp-mwifiex/mlan/
      /usr/bin/patch -F 0 -p1 < "$root/trials/native-channel.patch"
      join_flags+=(-DORCHARD_CHANNEL)
    fi
    if [[ $session == true ]]; then
      cp "$root"/radio/personal/Station{History.hpp,Refresh.inc,Metrics.inc} orchard/
      /usr/bin/patch -F 0 -p1 < "$root/trials/native-session.patch"
      /usr/bin/patch -F 0 -p1 < "$root/trials/native-metrics.patch"
      join_flags+=(-DORCHARD_SESSION)
    fi
    if [[ $recovery == true ]]; then
      cp "$root"/radio/personal/Station{Retry.hpp,Association.inc} orchard/
      /usr/bin/patch -F 0 -p1 < "$root/trials/native-recovery.patch"
      join_flags+=(-DORCHARD_RECOVERY)
      if [[ $hotspot_test == true ]]; then
        cp "$root/radio/personal/StationHotspot.inc" orchard/
        /usr/bin/patch -F 0 -p1 < "$root/trials/native-hotspot.patch"
        join_flags+=(-DORCHARD_HOTSPOT_TEST)
      fi
    fi
    if [[ $toggle == true ]]; then
      cp "$root/radio/personal/StationToggle.inc" orchard/
      /usr/bin/patch -F 0 -p1 < "$root/trials/native-toggle.patch"
      join_flags+=(-DORCHARD_TOGGLE)
    fi
    if [[ $compact == true ]]; then
      cp "$root/radio/personal/StationScratch.hpp" Contents/MacOS/
      /usr/bin/patch -F 0 -p1 < "$root/trials/native-stack.patch"
      /usr/bin/patch -F 0 -p1 < "$root/trials/native-compact.patch"
      scratch_host+=(-DORCHARD_SCRATCH_HOST)
      scratch_fault+=(-DORCHARD_SCRATCH_TEST)
      if [[ $receipt == true ]]; then verify_flags+=(--receipt)
      elif [[ $1 == native-fusion ]]; then verify_flags+=(--fusion)
      elif [[ $1 == native-clock ]]; then verify_flags+=(--clock)
      elif [[ $1 == native-mapped ]]; then verify_flags+=(--mapped)
      elif [[ $buffer == true ]]; then verify_flags+=(--buffer)
      else verify_flags+=(--stack); fi
      xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
        -fno-sanitize-recover=all -DORCHARD_SCRATCH_TEST -DMLAN_64BIT -DPCIE -DPCIE8897 \
        -DSTA_SUPPORT -DUAP_SUPPORT -DDEBUG_LEVEL1 -isystem nxp-mwifiex/mlan -I Contents/MacOS \
        "$root/tests/peer_scratch.cpp" -o native_scratch
      ./native_scratch
    fi
    if [[ $buffer == true ]]; then
      cp "$root"/radio/mapper/{RadioTrial,StationSpan}.hpp Contents/MacOS/
      for patch in station-submit station-receive station-lifetime station-span native-buffer; do
        /usr/bin/patch -F 0 -p1 < "$root/trials/$patch.patch"
      done
      if [[ $1 == native-mapped || $1 == native-clock || $1 == native-fusion ]]; then
        cp "$root"/radio/mapper/{StationDomain,RadioMapper}.hpp Contents/MacOS/
        cp "$root/radio/mapper/RadioMapper.cpp" Contents/MacOS/RadioMapper.inc
        /usr/bin/patch -F 0 -p1 < "$root/trials/native-mapped.patch"
      fi
      if [[ $1 == native-clock || $1 == native-fusion ]]; then
        cp "$root"/radio/clock/*.inc orchard/
        cp "$root"/radio/clock/Station{Clock,Timebase,Worker}.h nxp-mwifiex/mlan/
        /usr/bin/patch -F 0 -p1 < "$root/trials/native-clock.patch"
        objc=(-fobjc-arc -O2 -Wall -Wextra -Werror -Wl,-reproducible -framework Foundation)
        if [[ $receipt == true ]]; then
          cp "$root/radio/peer/ReceiptStamp.h" "$root/radio/clock/StationObserve.h" nxp-mwifiex/mlan/
          cp "$root/radio/clock/ReceiptRequest.hpp" orchard/
          objc+=(-DORCHARD_STATION_RECEIPT)
        fi
        xcrun clang "${objc[@]}" "$root/tests/station_clock.m" -o station_clock
        ./station_clock
        if [[ $1 == native-fusion ]]; then
          cp "$root"/radio/fusion/{RadioGate.inc,RadioPhase.hpp} "$root/fusion/TrialPeers.hpp" orchard/
          if [[ $board == true ]]; then
            cp "$root/fusion/BoardGate.inc" orchard/
            if [[ $lease == true ]]; then
              cp "$root/fusion/DomainLease.hpp" "$root/gpu/gp106/EngineReport.h" orchard/
              if [[ $pmu == true ]]; then cp "$root"/gpu/gp106/{BootLimits,PmuReport}.h orchard/; fi
            fi
            /usr/bin/patch -d orchard -F 0 -p1 < "$root/trials/board-peers.patch"
            if [[ $audit == true ]]; then
              /usr/bin/patch -d orchard -F 0 -p1 < "$root/trials/audit-peers.patch"
            fi
          fi
          /usr/bin/patch -F 0 -p1 < "$root/trials/native-fusion.patch"
          if [[ $receipt == true ]]; then
            /usr/bin/patch -F 0 -p1 < "$root/trials/native-receipt.patch"
          fi
          xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
            "$root/tests/fusion_phase.cpp" -o fusion_phase
          ./fusion_phase
          objc+=(-DORCHARD_FUSION)
        fi
        mkdir -p build
        xcrun clang "${objc[@]}" -framework CoreGraphics -framework SystemConfiguration -framework IOKit \
          "$root/radio/clock/request_clock.m" -o build/request-clock
      fi
      python3 -B "$root/tools/station_span.py" "$source" ${mapper_flags[@]+"${mapper_flags[@]}"}
    fi
  fi
  for test in native_wifi native_station native_workers native_binding; do
    xcrun clang++ -std=c++17 -Wall -Wextra -Werror -D__IO80211_TARGET=150200 -D__MAC_15_2=150200 \
      -Iorchard -Iwcl/AirportItlwm -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
      ${join_flags[@]+"${join_flags[@]}"} "$root/tests/$test.cpp" -o "$test"
    "./$test"
  done
  # Link MLAN's actual scan parser and beacon arena to the host callbacks.
  # LTO keeps unreachable hardware operations out of the fixture.
  scan=(-O1 -flto -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all
        -DMLAN_64BIT -DPCIE -DPCIE8897 -DSTA_SUPPORT -DUAP_SUPPORT -isystem nxp-mwifiex/mlan
        -std=gnu99 -fgnu89-inline '-Dfallthrough=__attribute__((fallthrough))'
        -Wno-pointer-sign -Wno-address-of-packed-member -target x86_64-apple-macos15.4)
  xcrun clang "${scan[@]}" -c "$root/tests/native_scan_io.c" -o native_scan_io.o
  xcrun clang "${scan[@]}" -c nxp-mwifiex/mlan/mlan_11h.c -o native_scan_11h.o
  host_flags=(-target x86_64-apple-macos15.4 -O1 -std=gnu++20 -nostdinc -fno-rtti -fno-exceptions
    -DKERNEL -DKERNEL_PRIVATE -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all
    -Wall -Wextra -Werror -Wno-deprecated-anon-enum-enum-conversion -Wno-inconsistent-missing-override
    -isystem MacKernelSDK/Headers -isystem wcl/include -isystem wcl/include/Airport
    -isystem wcl/AirportItlwm -isystem wcl/include/Airport/macOS15 -isystem nxp-mwifiex/mlan
    -isystem Contents/MacOS -isystem orchard)
  xcrun clang++ "${host_flags[@]}" -Wl,-dead_strip "$root/tests/native_host.cpp" \
    ${join_flags[@]+"${join_flags[@]}"} native_scan_io.o native_scan_11h.o -o native_host
  ./native_host
  if [[ $personal == true ]]; then
    # Keep the vendor response, port-release, WMM, TX and RX paths. Scan
    # and station ioctl are included by the fixtures to reach static APIs.
    # All 27 vendor units are present here, so this fixture needs no LTO.
    handoff=("${scan[@]}" -O0 -fno-lto -DDEBUG_LEVEL1 "${join_flags[@]}" -DORCHARD_RELEASE)
    units=(mlan_{11d,11h,11n,11ac,11ax,cfp,join,misc,wmm,11n_aggr,11n_rxreorder,init,meas,pcie,shim}
           mlan_{sta_cmd,sta_cmdresp,sta_event,sta_rx,sta_tx,txrx,uap_cmdevent,uap_ioctl,uap_txrx})
    sources=("${units[@]/#/nxp-mwifiex/mlan/}")
    xcrun clang "${handoff[@]}" -c "$root"/tests/native_{confirm,release}_io.c "${sources[@]/%/.c}"
    # Always trap an unexpected command rather than contacting a transport.
    xcrun clang "${handoff[@]}" -Dwlan_prepare_cmd=fixture_unused_prepare_cmd -c nxp-mwifiex/mlan/mlan_cmdevt.c
    # On the pinned Xcode, dead stripping or the new linker moves UBSan
    # prefixes away from their callbacks. Drop unused C++ kernel methods
    # at LTO instead; keep all sanitizer checks and the C objects intact.
    xcrun clang++ "${host_flags[@]}" -flto -fvisibility=hidden -Wl,-ld_classic \
      "${join_flags[@]}" -DORCHARD_START -DORCHARD_RELEASE \
      "$root/tests/native_confirm.cpp" native_{confirm,release}_io.o mlan_cmdevt.o "${units[@]/%/.o}" -o native_confirm
    ./native_confirm
  fi
  if [[ $hotspot_test == true ]]; then
    echo "Hotspot host tests only. No kext built, installed or loaded."
    exit 0
  fi
  # Use the real vendor cache and radio command/response routines. LTO keeps
  # unused transport functions out of this host-side sanitizer binary.
  power=(-O1 -flto -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all
         -DMLAN_64BIT -DPCIE -DPCIE8897 -DSTA_SUPPORT -DUAP_SUPPORT -isystem nxp-mwifiex/mlan)
  xcrun clang++ "${power[@]}" -std=c++17 -Wall -Wextra -Werror -Iorchard \
    -c "$root/tests/native_power.cpp" -o native_power.o
  xcrun clang "${power[@]}" -std=gnu99 -fgnu89-inline '-Dfallthrough=__attribute__((fallthrough))' \
    -Wno-pointer-sign -Wno-address-of-packed-member -Wl,-dead_strip native_power.o \
    ${join_flags[@]+"${join_flags[@]}"} nxp-mwifiex/mlan/mlan_cmdevt.c "$root/tests/native_power_io.c" -o native_power
  ./native_power
  if [[ $join == true ]]; then
    xcrun clang++ "${power[@]}" -std=c++17 -Wall -Wextra -Werror -Iorchard \
      -Wno-gnu-variable-sized-type-not-at-end -c "$root/tests/native_address.cpp" -o native_address.o
    xcrun clang "${power[@]}" -DORCHARD_SINGLE_STATION -std=gnu99 -fgnu89-inline \
      '-Dfallthrough=__attribute__((fallthrough))' -Wno-pointer-sign -Wno-address-of-packed-member \
      -Wl,-dead_strip native_address.o nxp-mwifiex/mlan/mlan_cmdevt.c \
      "$root/tests/native_address_io.c" -o native_address
    ./native_address
  fi
  # Omit absolute build paths from the native trial's STABS debug map.
  # Keep normal Mach-O symbols for the ABI and stack trace checks.
  cxxflags='OTHER_CPLUSPLUSFLAGS=$(inherited) -Wno-inconsistent-missing-override -Wno-deprecated-anon-enum-enum-conversion'
  if [[ $compact == true ]]; then cxxflags+=' -fstack-usage -Wframe-larger-than=2048'; fi
  if [[ $lease == true ]]; then cxxflags+=' -DORCHARD_DOMAIN_LEASE'; fi
  if [[ $pmu == true ]]; then cxxflags+=' -DORCHARD_HOST_SURVEY -DORCHARD_BOOT_LIMITS -DORCHARD_PMU_WINDOW'; fi
  if [[ $roles == true ]]; then
    python3 -B "$root/tools/role_survey.py" "$source"
    if [[ $mapped_proof == true ]]; then
      cp "$root/radio/peer/StartupRegion.h" nxp-mwifiex/mlan/
      /usr/bin/patch -F 0 -p1 < "$root/trials/native-proof.patch"
      if [[ $mapped_step == true ]]; then
        cp "$root/radio/peer/StationDefaults.h" nxp-mwifiex/mlan/
        /usr/bin/patch -F 0 -p1 < "$root/trials/paired-defaults.patch"
        /usr/bin/patch -F 0 -p1 < "$root/trials/native-step.patch"
        if [[ $mapped_bridge == true ]]; then
          /usr/bin/patch -F 0 -p1 < "$root/trials/paired-antenna.patch"
          /usr/bin/patch -F 0 -p1 < "$root/trials/native-bridge.patch"
          if [[ $mapped_dock == true ]]; then
            /usr/bin/patch -F 0 -p1 -d nxp-mwifiex/mlan < "$root/trials/role-local.patch"
            /usr/bin/patch -F 0 -p1 < "$root/trials/native-dock.patch"
            cxxflags+=' -DORCHARD_DOCK_ROLE -DORCHARD_LOCAL_ROLE'
          fi
        fi
      fi
    fi
    cxxflags+=' -DWIFI_DIRECT_SUPPORT -DORCHARD_ROLE_SURVEY'
    verify_flags=(--roles)
    if [[ $lease == true ]]; then verify_flags=(--lease); fi
    if [[ $pmu == true ]]; then verify_flags=(--pmu); fi
    if [[ $audit == true ]]; then verify_flags=(--audit); fi
    mapper_flags+=(--roles)
    python3 -B "$root/tools/station_span.py" "$source" "${mapper_flags[@]}"
    if [[ $mapped_handoff == true ]]; then
      /usr/bin/patch -F 0 -p1 < "$root/trials/native-handoff.patch"
      verify_flags=(--handoff)
      if [[ $mapped_owner == true ]]; then
        cp "$root/radio/fusion/StationOwnership.hpp" orchard/
        /usr/bin/patch -F 0 -p1 < "$root/trials/native-owner.patch"
        selection=()
        if [[ $mapped_mirror == true ]]; then
          cp "$root/radio/fusion/StationSelection.hpp" orchard/
          /usr/bin/patch -F 0 -p1 < "$root/trials/native-mirror.patch"
          selection=(-DORCHARD_SELECTION)
          if [[ $mapped_span == true ]]; then
            cp "$root/radio/fusion/StationBars.hpp" orchard/
            /usr/bin/patch -F 0 -p1 < "$root/trials/native-span.patch"
            xcrun clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
              -fno-sanitize-recover=all "$root/tests/station_bars.cpp" -o build/station-bars
            ./build/station-bars
          fi
        fi
        xcrun clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
          ${selection[@]+"${selection[@]}"} -I orchard "$root/tests/station_owner.cpp" -o build/station-owner
        ./build/station-owner
        verify_flags=(--owner)
        if [[ $mapped_mirror == true ]]; then verify_flags=(--mirror); fi
        if [[ $mapped_span == true ]]; then verify_flags=(--span); fi
        if [[ $mapped_proof == true ]]; then verify_flags=(--proof); fi
        if [[ $mapped_step == true ]]; then verify_flags=(--step); fi
        if [[ $mapped_bridge == true ]]; then verify_flags=(--bridge); fi
        if [[ $mapped_dock == true ]]; then verify_flags=(--dock); fi
      fi
    fi
  fi
  args+=(-jobs 1 GCC_GENERATE_DEBUGGING_SYMBOLS=NO 'OTHER_LDFLAGS=$(inherited) -Wl,-reproducible'
        'HEADER_SEARCH_PATHS=$(inherited) "$(PROJECT_DIR)/orchard" "$(PROJECT_DIR)/wcl/include" "$(PROJECT_DIR)/wcl/include/Airport" "$(PROJECT_DIR)/wcl/AirportItlwm"'
        "$cxxflags")
fi
xcodebuild "${args[@]}" \
  -configuration Release -derivedDataPath build/xcode CODE_SIGNING_ALLOWED=NO build \
  > "$results/marvell-reproducible-build.log" 2>&1
xcrun clang++ -std=c++17 -Wall -Wextra ${scratch_host[@]+"${scratch_host[@]}"} tests/firmware_protocol_test.cpp \
  Contents/MacOS/MarvellW8897FirmwareProtocol.cpp -o build/firmware_protocol_test
./build/firmware_protocol_test firmware/pcie8897_uapsta.bin \
  | tee "$results/firmware-protocol-test.log"
xcrun clang++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined \
  -I Contents/MacOS ${scratch_fault[@]+"${scratch_fault[@]}"} "$root/tests/firmware_fault_test.cpp" \
  Contents/MacOS/MarvellW8897FirmwareProtocol.cpp -o build/firmware_fault_test
./build/firmware_fault_test | tee "$results/firmware-fault-test.log"
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I Contents/MacOS "$root/tests/firmware_input_test.cpp" -o build/firmware_input_test
./build/firmware_input_test
for client in marvell_probe marvell_fwupload; do
  xcrun clang++ -std=c++17 -Wall -Wextra -framework IOKit -framework CoreFoundation \
    ${scratch_host[@]+"${scratch_host[@]}"} "local-test/$client.cpp" Contents/MacOS/MarvellW8897FirmwareProtocol.cpp \
    -o "build/$client"
done
if [[ ${1:-baseline} == scan-list ]]; then
  xcrun clang++ -std=c++17 -Wall -Wextra -Werror -I Contents/MacOS \
    -framework IOKit -framework CoreFoundation "$root/menu/scan_reader.cpp" -o build/orchard_scan_reader
fi
if [[ $mapped_dock == true && ${verify_flags[0]:-} != --dock ]]; then
  echo "Missing secondary address verification" >&2
  exit 1
fi
if [[ $mapped_bridge == true && $mapped_dock == false && ${verify_flags[0]:-} != --bridge ]]; then
  echo "Missing paired command plan verification" >&2
  exit 1
fi
if [[ $mapped_step == true && $mapped_bridge == false && ${verify_flags[0]:-} != --step ]]; then
  echo "Missing paired defaults verification" >&2
  exit 1
fi
if [[ $mapped_proof == true && $mapped_step == false && ${verify_flags[0]:-} != --proof ]]; then
  echo "Missing startup boundary verification" >&2
  exit 1
fi
if [[ $mapped_span == true && $mapped_proof == false && ${verify_flags[0]:-} != --span ]]; then
  echo "Missing BAR span verification" >&2
  exit 1
fi
if [[ $mapped_mirror == true && $mapped_span == false && ${verify_flags[0]:-} != --mirror ]]; then
  echo "Missing station selection verification" >&2
  exit 1
fi
if [[ $mapped_owner == true && $mapped_mirror == false && ${verify_flags[0]:-} != --owner ]]; then
  echo "Missing station owner verification" >&2
  exit 1
fi
if [[ $results == "$root/results/native-board-handoff" && ${verify_flags[0]:-} != --handoff ]]; then
  echo "Missing handoff verification" >&2
  exit 1
fi
python3 "$root/tools/verify_marvell_build.py" "$source" ${verify_flags[@]+"${verify_flags[@]}"} \
  > "$results/marvell-build-verification.json"
cat "$results/marvell-build-verification.json"
if [[ ${1:-baseline} == native* ]]; then
  python3 "$root/tools/verify_native_imports.py" build/xcode/Build/Products/Release/MarvellW8897Kext.kext \
    ${mapper_flags[@]+"${mapper_flags[@]}"}
fi
printf '\nBuild directory: %s\nNo driver was installed or loaded.\n' "$source"
