#!/bin/bash
# Build only. The no-argument helper is observational and never opens a device.
set -euo pipefail
[[ $# == 0 ]] || exit 2
cd "$(dirname "$0")/.."
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
[[ $(xcrun --sdk macosx --show-sdk-version) == 15.2 ]]
mkdir -p build
out=$(mktemp -d "$PWD/build/fusion.XXXXXXXX")
xcrun clang -Wall -Wextra -Werror -std=c11 tests/fusion_absence.c -framework IOKit -o "$out/test-absence"
"$out/test-absence"
mkdir -p "$out/mock/IOKit/pci" "$out/mock/libkern/c++"
for f in IOKit/{IOMapper,pci/IOPCIDevice}.h libkern/c++/{OSData,OSNumber,OSString}.h; do
    ln -s "$PWD/tests/fusion_registry.hpp" "$out/mock/$f"
done
cp fusion/{TrialPeers.hpp,BoardGate.inc} "$out/mock/"
/usr/bin/patch -d "$out/mock" -F 0 -p1 < trials/board-peers.patch
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I"$out/mock" -fobjc-arc -framework Foundation \
    tests/fusion_board.mm -o "$out/test-board"
"$out/test-board"
lease=(-DORCHARD_ENGINE_PATHS -DORCHARD_POWER_DRAIN -DORCHARD_DOMAIN_LEASE)
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
    -fno-sanitize-recover=all "${lease[@]}" -I"$out/mock" -Ifusion -Igpu/gp106 -fobjc-arc \
    -framework Foundation -framework IOKit tests/fusion_board.mm -o "$out/test-lease"
"$out/test-lease"
pmu=("${lease[@]}" -DORCHARD_HOST_SURVEY -DORCHARD_BOOT_LIMITS -DORCHARD_PMU_WINDOW)
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
    -fno-sanitize-recover=all "${pmu[@]}" -I"$out/mock" -Ifusion -Igpu/gp106 -fobjc-arc \
    -framework Foundation -framework IOKit tests/fusion_board.mm -o "$out/test-pmu"
"$out/test-pmu"
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
    -fno-sanitize-recover=all -DORCHARD_STATION_LEASE -I"$out/mock" -Icamera/mapper \
    tests/station_video.cpp -o "$out/test-station"
"$out/test-station"
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
    -fno-sanitize-recover=all -DORCHARD_STATION_LEASE -DORCHARD_DOMAIN_LEASE -I"$out/mock" -Icamera/mapper -Ifusion -Igpu/gp106 \
    tests/station_video.cpp -o "$out/test-private-station"
"$out/test-private-station"
audit=("${pmu[@]}" -DORCHARD_BOARD_AUDIT)
/usr/bin/patch -d "$out/mock" -F 0 -p1 < trials/audit-peers.patch
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
    -fno-sanitize-recover=all "${audit[@]}" -I"$out/mock" -Ifusion -Igpu/gp106 -fobjc-arc \
    -framework Foundation -framework IOKit tests/fusion_board.mm -o "$out/test-audit"
"$out/test-audit"
flags=(-arch x86_64 -fobjc-arc -O2 -Wall -Wextra -Werror -Wl,-reproducible
       -framework Foundation -framework CoreGraphics -framework SystemConfiguration -framework IOKit)
xcrun clang "${flags[@]}" fusion/request_trial.m -o "$out/request-trial"
xcrun clang "${flags[@]}" -DORCHARD_STATION_VIDEO fusion/request_trial.m -o "$out/request-color"
xcrun clang "${flags[@]}" -DORCHARD_STATION_VIDEO -DORCHARD_BOARD_WINDOW fusion/request_trial.m -o "$out/request-board"
xcrun clang "${flags[@]}" "${lease[@]}" -DORCHARD_STATION_VIDEO -DORCHARD_BOARD_WINDOW \
    fusion/request_trial.m -o "$out/request-lease"
xcrun clang "${flags[@]}" "${pmu[@]}" -DORCHARD_STATION_VIDEO -DORCHARD_BOARD_WINDOW \
    fusion/request_trial.m -o "$out/request-pmu"
xcrun clang "${flags[@]}" "${audit[@]}" -DORCHARD_STATION_VIDEO -DORCHARD_BOARD_WINDOW \
    fusion/request_trial.m -o "$out/request-audit"
xcrun clang "${flags[@]}" -DORCHARD_FUSION radio/clock/request_clock.m -o "$out/request-clock"
xcrun clang "${flags[@]}" -DORCHARD_READ_ONLY_DIAGNOSTICS fusion/request_trial.m -o "$out/diagnose"
python3 -B tools/stage_board_all.py check-build "$out"
shasum -a 256 "$out/request-trial" "$out/request-clock" "$out/diagnose" "$out/request-color" "$out/request-board"
shasum -a 256 "$out/request-lease" "$out/request-pmu" "$out/request-audit"
