#!/bin/bash
# 25-early-stop.sh <tag> [<tag>...] : watch NGLR runs and stop a run as soon as its result is known.
# A run that hits a launchd assertion, a reboot or a kernel panic is stopped at once (its qemu,
# found by its own image name, is sent SIGTERM; no other instance is touched), so a broken build
# costs two minutes instead of the whole run.  Prints one line per event:
#   <tag> FAIL <what>    the run was stopped
#   <tag> UP             first viewDidAppear (the watch face is on screen)
# Exits when every tag has a FAIL line or has ended (EXIT_ON_UP=1: or is UP).  STOP_ON_FAIL=0 only reports.
L="$(cd "$(dirname "$0")/../../../run/logs" && pwd)"; start=$(date +%s)
declare -A done up
while :; do
    left=0
    for t in "$@"; do
        [ -n "${done[$t]:-}" ] && continue; left=1
        f="$L/$t.serial.log"
        [ -f "$f" ] && [ "$(stat -f %m "$f")" -ge "$start" ] || continue
        if [ -z "${up[$t]:-}" ] && grep -a -q 'mvc viewDidAppear' "$f"; then up[$t]=1; echo "$t UP"; [ "${EXIT_ON_UP:-0}" = 1 ] && { done[$t]=1; continue; }; fi
        bad=$(grep -a -m1 -o -E 'assertion failed[^\n]{0,80}|MACH Reboot|panic\([^\n]{0,60}' "$f")
        if [ -n "$bad" ]; then
            done[$t]=1; echo "$t FAIL $bad"
            if [ "${STOP_ON_FAIL:-1}" = 1 ]; then
                for p in $(pgrep -f 'qemu-system-arm'); do
                    lsof -p "$p" 2>/dev/null | grep -q -E "/${t}\.hfs$" && kill "$p"
                done
            fi
        elif ! pgrep -f 'qemu-system-arm' >/dev/null && [ -f "$f" ]; then
            done[$t]=1; echo "$t ENDED"
        fi
    done
    [ $left = 0 ] && exit 0
    sleep 3
done
