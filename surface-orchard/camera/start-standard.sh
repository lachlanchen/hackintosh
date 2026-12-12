#!/bin/sh
# Only the first continuous build defaults to the failed binned full mode.
# Do not change the field on a subsequent USB experiment or unknown OS.
set -eu
export LC_ALL=C
field='/Library/Application Support/SurfaceOrchard/Camera/front-field'
[ "$(/usr/bin/sw_vers -buildVersion)" = 24G720 ] || exit 0
loaded=$(/usr/bin/kmutil showloaded --list-only 2>/dev/null) || exit 1
if ! printf '%s\n' "$loaded" | /usr/bin/awk '
    $6=="art.lazying.driver.OrchardFrontVideo" {
        count++
        correct=($8=="4989D642-1E83-37B3-AF6D-7C3FF1922B4C")
    }
    END {exit !(count==1 && correct)}'; then
    exit 0
fi
case $("$field") in
    standard) exit 0 ;;
    full|wide) exec "$field" standard ;;
    *) exit 1 ;;
esac
