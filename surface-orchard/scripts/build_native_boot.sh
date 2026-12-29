#!/bin/sh
# Build and test one local policy. No installation or startup.
set -eu
mode=${1:-usb}
registry=false
login=false
snapshot=false
direct=false
case "$mode" in
    direct) mode=settled; registry=true; login=true; snapshot=true; direct=true ;;
    direct-usb) mode=settled-usb; registry=true; login=true; snapshot=true; direct=true ;;
    snapshot) mode=settled; registry=true; login=true; snapshot=true ;;
    snapshot-usb) mode=settled-usb; registry=true; login=true; snapshot=true ;;
    login) mode=settled; registry=true; login=true ;;
    login-usb) mode=settled-usb; registry=true; login=true ;;
    registry) mode=settled; registry=true ;;
    registry-usb) mode=settled-usb; registry=true ;;
esac
case "$mode" in
    usb) name=native-boot; set -- ;;
    early-usb) name=native-boot; set -- -DORCHARD_EARLY -DORCHARD_EARLY_USB radio/EarlyStation.swift ;;
    normal) name=normal-boot; set -- -DORCHARD_NORMAL ;;
    early) name=normal-boot; set -- -DORCHARD_NORMAL -DORCHARD_EARLY radio/EarlyStation.swift ;;
    settled) name=normal-boot; set -- -DORCHARD_NORMAL -DORCHARD_EARLY radio/EarlyStation.swift ;;
    settled-usb) name=native-boot; set -- -DORCHARD_EARLY -DORCHARD_EARLY_USB radio/EarlyStation.swift ;;
    *) exit 2 ;;
esac
cd "$(dirname "$0")/.."
mkdir -p build
tmp=$(/usr/bin/mktemp -d "$PWD/build/native.XXXXXXXX")
src=radio
if [ "$mode" != usb ]; then
    src="$tmp/radio"
    mkdir "$src"
    cp radio/StationBoot.swift radio/NativeBoot.swift "$src"
    /usr/bin/patch -d "$tmp" -F 0 -p1 -i "$PWD/trials/normal-start.patch"
    case "$mode" in
        early|early-usb|settled|settled-usb)
            /usr/bin/patch -d "$tmp" -F 0 -p1 -i "$PWD/trials/early-start.patch" ;;
    esac
    if [ "$mode" = early-usb ] || [ "$mode" = settled-usb ]; then
        # Reuse the early lifecycle, but keep the USB marker and USB hardware requirements.
        cp radio/StationBoot.swift "$src"
    fi
    if [ "$mode" = early-usb ]; then
        /usr/bin/patch -d "$tmp" -F 0 -p1 -i "$PWD/trials/early-usb.patch"
    fi
    if [ "$mode" = settled ] || [ "$mode" = settled-usb ]; then
        /usr/bin/patch -d "$tmp" -F 0 -p1 -i "$PWD/trials/settled-start.patch"
        set -- "$@" -DORCHARD_SETTLED radio/StationWindow.swift
        if [ "$login" = true ]; then
            /usr/bin/patch -d "$tmp" -F 0 -p1 -i "$PWD/trials/login-start.patch"
            set -- "$@" -DORCHARD_LOGIN_WAIT radio/StationLogin.swift
        fi
    fi
fi
snapshot_flag=
if [ "$snapshot" = true ]; then
    snapshot_flag=-DORCHARD_SNAPSHOT
    set -- "$@" "$snapshot_flag"
fi
/usr/bin/xcrun swiftc "$@" -warnings-as-errors -parse-as-library \
    "$src/StationBoot.swift" tests/station_boot.swift -o "$tmp/test-boot"
"$tmp/test-boot"
if [ "$mode" = settled ] || [ "$mode" = settled-usb ]; then
    set -- "$@" radio/StationReadiness.swift
fi
if [ "$registry" = true ]; then
    set -- "$@" -DORCHARD_REGISTRY radio/StationRegistry.swift
    if [ "$direct" = true ]; then
        set -- "$@" -DORCHARD_DIRECT radio/StationOwner.swift
        /usr/bin/xcrun swiftc -O -warnings-as-errors -parse-as-library "$snapshot_flag" -DORCHARD_DIRECT \
            radio/StationOwner.swift radio/StationRegistry.swift tests/station_registry.swift -o "$tmp/compare-registry"
        /usr/bin/xcrun swiftc -O -warnings-as-errors -parse-as-library \
            radio/StationOwner.swift tests/station_owner.swift -o "$tmp/compare-owner"
        "$tmp/compare-owner" --policy
    else
        /usr/bin/xcrun swiftc -O -warnings-as-errors -parse-as-library ${snapshot_flag:+"$snapshot_flag"} \
            radio/StationRegistry.swift tests/station_registry.swift -o "$tmp/compare-registry"
    fi
fi
/usr/bin/xcrun swiftc "$@" -O -warnings-as-errors -parse-as-library \
    "$src/StationBoot.swift" "$src/NativeBoot.swift" -o "$tmp/$name"
/usr/bin/codesign --sign - --identifier "art.lazying.surface-orchard.$name" \
    --timestamp=none --options runtime "$tmp/$name"
/usr/bin/codesign --verify --strict "$tmp/$name"
/usr/bin/shasum -a 256 "$tmp/$name"
