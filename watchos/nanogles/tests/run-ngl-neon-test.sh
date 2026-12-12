#!/bin/bash
# Host build of ngl.c + ngsl.c with tests/ngl_neon_test.c; runs it. Needs a NEON host (arm64).
set -euo pipefail
ng="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$ng/host/build"
clang -O1 -g -ffp-contract=off -Wall -Wno-unused-parameter -Wno-unused-variable -I "$ng/sw" -I "$ng/tests" \
    "$ng/tests/ngl_neon_test.c" "$ng/sw/ngl.c" "$ng/sw/ngsl.c" "$ng/sw/ngsl_cache.c" -lm -o "$ng/host/build/ngl_neon_test"
"$ng/host/build/ngl_neon_test"
