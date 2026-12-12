#!/bin/sh
# Only the first continuous build defaults to the failed binned full mode.
# Do not change the field on a subsequent USB experiment or unknown OS.
set -eu
export LC_ALL=C
field='/Library/Application Support/SurfaceOrchard/Camera/front-field'
[ "$(/usr/bin/sw_vers -buildVersion)" = 24G720 ] || exit 0

# launchd can start before the injected service publishes FrontField. Poll only
# for presence, and never retry a write or touch an unrelated build.
for delay in 0 1 2; do
    if [ "$delay" -ne 0 ]; then /bin/sleep "$delay"; fi
    loaded=$(/usr/bin/kmutil showloaded --list-only 2>/dev/null) || exit 1
    match=$(printf '%s\n' "$loaded" | /usr/bin/awk '
        $6=="art.lazying.driver.OrchardFrontVideo" {
            count++
            correct=($8=="4989D642-1E83-37B3-AF6D-7C3FF1922B4C")
        }
        END {print !count ? "absent" : (count==1 && correct ? "tested" : "skip")}')
    case "$match" in
        absent) continue ;;
        tested) break ;;
        skip) exit 0 ;;
        *) exit 1 ;;
    esac
done
[ "$match" = tested ] || exit 0
for delay in 0 1 2 3; do
    if [ "$delay" -ne 0 ]; then /bin/sleep "$delay"; fi
    if mode=$("$field"); then
        case "$mode" in
            standard) exit 0 ;;
            full|wide) exec "$field" standard ;;
            *) exit 1 ;;
        esac
    else
        [ "$?" -eq 77 ] || exit 1
    fi
done
exit 1
