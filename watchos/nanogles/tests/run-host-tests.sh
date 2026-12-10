#!/usr/bin/env bash
# Build and run the NanoGLES host reference test suite (NG-02, L1 gate).
#
#   bash tests/run-host-tests.sh [output-dir]
#
# The host reference backend is Apple's GLES2 implementation as shipped in the
# iOS Simulator runtime. It is a genuine GLES2 stack with a real GLSL ES 1.00
# compiler ("Apple Software Renderer" on this host), so shader status, info logs
# and pixels are the implementation's, not ours.
#
# Everything is measured: the script refuses to report PASS if the suite did not
# actually run. Outputs go to run/nanogles/<run_id>/ unless a directory is given.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
ng="$(cd "$here/.." && pwd)"
root="$(cd "$ng/../../.." && pwd)"          # nano7-watchos workspace root

DEVICE="${N31_SIM_DEVICE:-4EFFF473-6899-4D91-986C-9D85C3A904D5}"
SDK="$(xcrun --sdk iphonesimulator --show-sdk-path)"
BUILD="$ng/host/build"
mkdir -p "$BUILD"

run_id="${NANOGLES_RUN_ID:-NG-02-$(date +%Y%m%dT%H%M%S)}"
out="${1:-$root/run/nanogles/$run_id}"
mkdir -p "$out"

echo "== compiling host reference suite for the simulator"
clang -x objective-c -target arm64-apple-ios17.0-simulator -isysroot "$SDK" \
    -fobjc-arc -O2 -Wall -Wextra -Wno-unused-parameter -DGLES_SILENCE_DEPRECATION=1 \
    -I "$ng/include" \
    "$ng/core/ng_ops.c" "$ng/core/ng_checked.c" "$ng/tools/ng_png.c" \
    "$ng/backend/ng_host.m" "$ng/tests/ng_tests.m" \
    -framework OpenGLES -framework Foundation -lz \
    -o "$BUILD/ng_tests"

echo "== preparing simulator $DEVICE"
state="$(xcrun simctl list devices | grep "$DEVICE" | grep -o '(Booted)\|(Shutdown)' | tr -d '()' || true)"
if [ "$state" != "Booted" ]; then
    xcrun simctl boot "$DEVICE" >/dev/null 2>&1 || true
    xcrun simctl bootstatus "$DEVICE" -b >/dev/null 2>&1 || true
fi

echo "== running suite"
set +e
xcrun simctl spawn "$DEVICE" "$BUILD/ng_tests" "$out" 2>&1 | tee "$out/host-tests.stdout.txt"
rc=${PIPESTATUS[0]}
set -e

echo "== exit $rc  artifacts: $out"
ls -la "$out"
exit "$rc"
