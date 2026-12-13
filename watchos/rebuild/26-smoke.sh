#!/bin/bash
# 26-smoke.sh <kernel bundle> [<dylib>] : two-minute pre-flight before any long run.
# Boots the 2.2.2 image once with the given kernel and shim and stops at the first verdict:
# PASS when the watch face appears, FAIL on a launchd assertion, reboot or panic, or after
# 300 s without a face.  Run it after every kernel or shim build; a long batch on a build that
# cannot boot wastes the whole batch.
set -u
here="$(cd "$(dirname "$0")" && pwd)"; L="$here/../../../run/logs"
tag="smoke$$"; k="${1:?kernel bundle}"; d="${2:-}"
if [ -n "$d" ]; then export NGLR_DYLIB="$d"; fi
NGLR_BUNDLE="$k" NGLR_NOBTN=1 bash "$here/18-nglr-run.sh" "$tag" "nglr img2x zeuslist" 300 >/dev/null 2>&1 &
run=$!
v=$(STOP_ON_FAIL=1 EXIT_ON_UP=1 timeout 330 bash "$here/25-early-stop.sh" "$tag" | grep -m1 -E ' UP| FAIL')
for p in $(pgrep -f 'qemu-system-arm'); do lsof -p "$p" 2>/dev/null | grep -q "/${tag}.hfs$" && kill "$p"; done
wait $run 2>/dev/null
case "$v" in *UP*) echo "PASS smoke: face on screen ($k)"; exit 0;; *) echo "FAIL smoke: ${v:-no face in 300 s} ($k)"; exit 1;; esac
