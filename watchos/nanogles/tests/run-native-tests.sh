#!/usr/bin/env bash
# Build and run the portable NanoGLES tests natively (no GL, no guest, no firmware).
#
#   bash tests/run-native-tests.sh [output-dir]
#
# These cover the parts that must work identically on the host and on armv7k:
# the op catalogue + validator, checked arithmetic, and the wire protocol
# including malformed-packet rejection and a deterministic fuzz pass.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
ng="$(cd "$here/.." && pwd)"
root="$(cd "$ng/../../.." && pwd)"

run_id="${NANOGLES_RUN_ID:-NG-02b-native-$(date +%Y%m%dT%H%M%S)}"
out="${1:-$root/run/nanogles/$run_id}"
mkdir -p "$out" "$ng/host/build"

echo "== compiling portable tests (native, $(uname -m))"
clang -O2 -Wall -Wextra -Wno-unused-parameter -I "$ng/include" \
    "$ng/core/ng_ops.c" "$ng/core/ng_checked.c" "$ng/core/ng_protocol.c" \
    "$ng/tests/ng_proto_tests.c" -o "$ng/host/build/ng_proto_tests"

# The frontend core is tested against tests/ng_fake_backend.c, a TEST DOUBLE.
# A pass there proves the bookkeeping obeys the rules; it is not a GL result.
clang -O2 -Wall -Wextra -Wno-unused-parameter -I "$ng/include" \
    "$ng/core/ng_ops.c" "$ng/core/ng_checked.c" "$ng/core/ng_frontend.c" \
    "$ng/tests/ng_fake_backend.c" "$ng/tests/ng_frontend_tests.c" \
    -o "$ng/host/build/ng_frontend_tests" -lpthread

# The software backend is a real renderer for its documented subset; its tests use
# analytic expectations, so they are independent of any reference implementation.
clang -O2 -Wall -Wextra -Wno-unused-parameter -I "$ng/include" \
    "$ng/core/ng_ops.c" "$ng/core/ng_checked.c" "$ng/core/ng_glsl.c" \
    "$ng/backend/ng_soft.c" "$ng/tests/ng_soft_tests.c" -o "$ng/host/build/ng_soft_tests"

# GLSL front end: really tokenises and parses, and refuses what it cannot classify.
clang -O2 -Wall -Wextra -Wno-unused-parameter -I "$ng/include" \
    "$ng/core/ng_glsl.c" "$ng/tests/ng_glsl_tests.c" -o "$ng/host/build/ng_glsl_tests"

# Software backend draw path: real triangles through the parser + rasteriser.
clang -O2 -Wall -Wextra -Wno-unused-parameter -I "$ng/include" \
    "$ng/core/ng_ops.c" "$ng/core/ng_checked.c" "$ng/core/ng_glsl.c" \
    "$ng/backend/ng_soft.c" "$ng/tools/ng_png.c" \
    "$ng/tests/ng_soft_draw_tests.c" -o "$ng/host/build/ng_soft_draw_tests" -lz

# Textured draw through the software backend.
clang -O2 -Wall -Wextra -Wno-unused-parameter -I "$ng/include" \
    "$ng/core/ng_ops.c" "$ng/core/ng_checked.c" "$ng/core/ng_glsl.c" \
    "$ng/backend/ng_soft.c" "$ng/tools/ng_png.c" \
    "$ng/tests/ng_soft_tex_tests.c" -o "$ng/host/build/ng_soft_tex_tests" -lz

# Surface ownership/generation contract (NG-05 producer side).
clang -O2 -Wall -Wextra -Wno-unused-parameter -I "$ng/include" \
    "$ng/core/ng_checked.c" "$ng/core/ng_surface.c" "$ng/core/ng_ops.c" \
    "$ng/core/ng_glsl.c" "$ng/backend/ng_soft.c" \
    "$ng/tests/ng_surface_tests.c" -o "$ng/host/build/ng_surface_tests"

rc=0
echo "== wire protocol suite"
set +e
"$ng/host/build/ng_proto_tests" 2>&1 | tee "$out/protocol-tests.stdout.txt"
prc=${PIPESTATUS[0]}
set -e
[ "$prc" = "0" ] || rc=$prc

echo "== frontend core suite (test double, not GL)"
set +e
"$ng/host/build/ng_frontend_tests" 2>&1 | tee "$out/frontend-tests.stdout.txt"
frc=${PIPESTATUS[0]}
set -e
[ "$frc" = "0" ] || rc=$frc

echo "== software backend suite"
set +e
"$ng/host/build/ng_soft_tests" 2>&1 | tee "$out/soft-tests.stdout.txt"
src2=${PIPESTATUS[0]}
set -e
[ "$src2" = "0" ] || rc=$src2

echo "== GLSL front end suite"
set +e
"$ng/host/build/ng_glsl_tests" 2>&1 | tee "$out/glsl-tests.stdout.txt"
grc=${PIPESTATUS[0]}
set -e
[ "$grc" = "0" ] || rc=$grc

echo "== software draw suite"
set +e
"$ng/host/build/ng_soft_draw_tests" "$out" 2>&1 | tee "$out/soft-draw.stdout.txt"
drc=${PIPESTATUS[0]}
set -e
[ "$drc" = "0" ] || rc=$drc

echo "== software textured draw suite"
set +e
"$ng/host/build/ng_soft_tex_tests" "$out" 2>&1 | tee "$out/soft-tex.stdout.txt"
trc=${PIPESTATUS[0]}
set -e
[ "$trc" = "0" ] || rc=$trc

echo "== surface contract suite"
set +e
"$ng/host/build/ng_surface_tests" 2>&1 | tee "$out/surface-tests.stdout.txt"
urc=${PIPESTATUS[0]}
set -e
[ "$urc" = "0" ] || rc=$urc

echo "== exit $rc (protocol=$prc frontend=$frc software=$src2 glsl=$grc draw=$drc tex=$trc surface=$urc)  artifacts: $out"
exit "$rc"
