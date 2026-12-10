#!/usr/bin/env bash
# Compare the host reference and the software backend on the same fixtures.
#
#   bash tools/compare-backends.sh [<run-dir>]
#
# Work order §7.5 asks that results from multiple backends be compared and the
# differences noted. This script makes that comparison a *check* rather than a
# manual observation: it runs both suites, then compares the PNGs each produces for
# the same scene and reports the exact number of differing pixels.
#
# Exit 0 only if every comparable fixture matches. A difference is not necessarily a
# bug — but it must be seen and recorded, never assumed away.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
ng="$(cd "$here/.." && pwd)"
root="$(cd "$ng/../../.." && pwd)"
out="${1:-$root/run/nanogles/backends-$(date +%Y%m%dT%H%M%S)}"
mkdir -p "$out"
DEVICE="${N31_SIM_DEVICE:-4EFFF473-6899-4D91-986C-9D85C3A904D5}"
SDK="$(xcrun --sdk iphonesimulator --show-sdk-path)"

echo "== building both suites"
clang -x objective-c -target arm64-apple-ios17.0-simulator -isysroot "$SDK" \
    -fobjc-arc -O2 -Wno-unused-parameter -DGLES_SILENCE_DEPRECATION=1 -I "$ng/include" \
    "$ng/core/ng_ops.c" "$ng/core/ng_checked.c" "$ng/tools/ng_png.c" \
    "$ng/backend/ng_host.m" "$ng/tests/ng_tests.m" \
    -framework OpenGLES -framework Foundation -lz -o "$ng/host/build/ng_tests"
clang -O2 -Wno-unused-parameter -I "$ng/include" \
    "$ng/core/ng_ops.c" "$ng/core/ng_checked.c" "$ng/core/ng_glsl.c" \
    "$ng/backend/ng_soft.c" "$ng/tools/ng_png.c" \
    "$ng/tests/ng_soft_draw_tests.c" -o "$ng/host/build/ng_soft_draw_tests" -lz
clang -O2 -Wno-unused-parameter -I "$ng/include" \
    "$ng/core/ng_ops.c" "$ng/core/ng_checked.c" "$ng/core/ng_glsl.c" \
    "$ng/backend/ng_soft.c" "$ng/tools/ng_png.c" \
    "$ng/tests/ng_soft_tex_tests.c" -o "$ng/host/build/ng_soft_tex_tests" -lz

state="$(xcrun simctl list devices | grep "$DEVICE" | grep -o '(Booted)\|(Shutdown)' | tr -d '()' || true)"
[ "$state" = "Booted" ] || { xcrun simctl boot "$DEVICE" >/dev/null 2>&1 || true; xcrun simctl bootstatus "$DEVICE" -b >/dev/null 2>&1 || true; }

echo "== running the host reference"
xcrun simctl spawn "$DEVICE" "$ng/host/build/ng_tests" "$out" > "$out/host.stdout.txt" 2>&1 || true
echo "== running the software backend"
"$ng/host/build/ng_soft_draw_tests" "$out" > "$out/soft-draw.stdout.txt" 2>&1 || true
"$ng/host/build/ng_soft_tex_tests" "$out" > "$out/soft-tex.stdout.txt" 2>&1 || true

echo "== comparing"
python3 - "$out" <<'PY'
import hashlib, os, sys
import zlib, struct

def read_png(path):
    """Minimal PNG reader for the RGBA8 files these suites write."""
    d = open(path, 'rb').read()
    assert d[:8] == b'\x89PNG\r\n\x1a\n'
    i, w, h, idat = 8, 0, 0, b''
    while i < len(d):
        ln = struct.unpack('>I', d[i:i+4])[0]; typ = d[i+4:i+8]; body = d[i+8:i+8+ln]
        if typ == b'IHDR': w, h = struct.unpack('>II', body[:8])
        elif typ == b'IDAT': idat += body
        i += 12 + ln
    raw = zlib.decompress(idat)
    stride = w * 4
    rows = []
    for y in range(h):
        assert raw[y*(stride+1)] == 0, "only filter type 0 is expected here"
        rows.append(raw[y*(stride+1)+1:(y+1)*(stride+1)])
    return w, h, rows

pairs = [("T03 triangle", "T03-triangle-client.png", "soft-T03-triangle.png"),
         ("T06 textured quad", "T06-texture.png", "soft-T06-texture.png")]
fails = 0
for name, a, b in pairs:
    pa, pb = os.path.join(sys.argv[1], a), os.path.join(sys.argv[1], b)
    if not (os.path.exists(pa) and os.path.exists(pb)):
        print("  %-20s SKIP (missing artifact)" % name); fails += 1; continue
    ha = hashlib.sha256(open(pa,'rb').read()).hexdigest()
    hb = hashlib.sha256(open(pb,'rb').read()).hexdigest()
    wa, wh, ra = read_png(pa); wb, wh2, rb = read_png(pb)
    if (wa, wh) != (wb, wh2):
        print("  %-20s FAIL (size differs %sx%s vs %sx%s)" % (name, wa, wh, wb, wh2)); fails += 1; continue
    diff = 0; maxd = 0
    for y in range(wh):
        for x in range(wa):
            p, q = ra[y][x*4:x*4+4], rb[y][x*4:x*4+4]
            d = max(abs(p[k]-q[k]) for k in range(4))
            if d: diff += 1
            if d > maxd: maxd = d
    status = "MATCH" if diff == 0 else "DIFFER"
    print("  %-20s %s  %dx%d  differing=%d/%d  max_delta=%d" %
          (name, status, wa, wh, diff, wa*wh, maxd))
    if diff:
        print("      host sha256 %s" % ha[:24]); print("      soft sha256 %s" % hb[:24])
        fails += 1
sys.exit(1 if fails else 0)
PY
rc=$?
echo "== artifacts: $out"
exit $rc
