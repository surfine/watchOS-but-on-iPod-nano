#!/bin/bash
# Host build of ngl.c + ngsl.c with tests/ngl_ctex_test.c; runs it.
set -euo pipefail
ng="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$ng/host/build"
clang -O1 -g -Wall -Wno-unused-parameter -I "$ng/sw" "$ng/tests/ngl_ctex_test.c" \
    "$ng/sw/ngl.c" "$ng/sw/ngsl.c" "$ng/sw/ngsl_cache.c" -lm -o "$ng/host/build/ngl_ctex_test"
"$ng/host/build/ngl_ctex_test"
