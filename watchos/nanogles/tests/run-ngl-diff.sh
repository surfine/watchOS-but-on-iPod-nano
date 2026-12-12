#!/usr/bin/env bash
# Differential test: Apple GLES2 (iOS Simulator) vs NanoGLES ngl (software GLES2).
#   bash tests/run-ngl-diff.sh [corpus files...]
# Corpus files hold Apple shader sources extracted locally; they are inputs
# only and must never be committed.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
ng="$(cd "$here/.." && pwd)"
DEVICE="${N31_SIM_DEVICE:-4EFFF473-6899-4D91-986C-9D85C3A904D5}"
SDK="$(xcrun --sdk iphonesimulator --show-sdk-path)"
BUILD="$ng/host/build"; mkdir -p "$BUILD"
out="${NGL_DIFF_OUT:-$BUILD/ngl-diff-out}"; mkdir -p "$out"
clang -x objective-c -target arm64-apple-ios17.0-simulator -isysroot "$SDK" \
    -fobjc-arc -O2 -g -Wall -Wextra -Wno-unused-parameter -DGLES_SILENCE_DEPRECATION=1 \
    -I "$ng/sw" "$ng/tests/ngl_diff.m" -x c "$ng/sw/ngl.c" "$ng/sw/ngsl.c" "$ng/sw/ngsl_cache.c" \
    -framework OpenGLES -framework Foundation -o "$BUILD/ngl_diff"
state="$(xcrun simctl list devices | grep "$DEVICE" | grep -o '(Booted)\|(Shutdown)' | tr -d '()' || true)"
if [ "$state" != "Booted" ]; then xcrun simctl boot "$DEVICE" >/dev/null 2>&1 || true; xcrun simctl bootstatus "$DEVICE" -b >/dev/null 2>&1 || true; fi
SIMCTL_CHILD_NGL_BENCH="${NGL_BENCH:-0}" SIMCTL_CHILD_NGL_DIFF_OUT="$out" xcrun simctl spawn "$DEVICE" "$BUILD/ngl_diff" "$@"
