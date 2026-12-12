#!/bin/bash
# Instructions per bilinear sample (sw/ngl.c sample_level), NEON build vs scalar build (D-032).
# Compiles the sampling code from the current sw/ngl.c for a bare-metal Cortex-A5 with
# -ffp-contract=off (the guest build emits no fused multiply-add either), runs 1024 samples of
# the face quad (314 texture -> 241 pixels, bilinear, clamp) in Unicorn and prints instructions
# per call by function. floorf is a stand-in function here, not the guest libm, and the calls
# are not inlined into a rasterizer: the numbers compare the two builds, they are not cycles.
# Needs: clang, arm-none-eabi-gcc/binutils, Python with unicorn (PYTHON=/path/to/python).
# Usage: tools/icount/icount.sh [workdir]
set -e; here="$(cd "$(dirname "$0")" && pwd)"; ng="$(cd "$here/../.." && pwd)"; H="${1:-$ng/host/build/icount}"; mkdir -p "$H"
S1=$(grep -n 'int wrap_coord(int i, int n, unsigned mode) {' "$ng/sw/ngl.c" | cut -d: -f1)
S2=$(grep -n '^static void sampler_cb' "$ng/sw/ngl.c" | cut -d: -f1)
{ cat <<'H1'
#include <stdint.h>
typedef unsigned int size_t;
#define memcpy __builtin_memcpy
static int memcmp(const void *a, const void *b, size_t n) { const unsigned char *x = a, *y = b; for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return 1; return 0; }
#define MAX_LEVELS 12
#define GL_REPEAT 0x2901
#define GL_MIRRORED_REPEAT 0x8370
#define GL_CLAMP_TO_EDGE 0x812F
__attribute__((noinline)) float floorf(float x) { int i = (int)x; float f = (float)i; return f > x ? f - 1 : f; }
float fabsf(float x) { return x < 0 ? -x : x; }
int ngl_neon_disable, ngl_neon_check; void (*ngl_neon_report)(int, int);
typedef struct tex { unsigned target; uint8_t *img[6][MAX_LEVELS]; int w[6][MAX_LEVELS], h[6][MAX_LEVELS]; unsigned ifmt; unsigned min_f, mag_f, wrap_s, wrap_t; } tex;
H1
sed -n "${S1},$((S2-1))p" "$ng/sw/ngl.c" | grep -v -E '^(int ngl_neon_disable;|int ngl_neon_check;|void \(\*ngl_neon_report\))'
cat <<'H2'
static uint8_t img[314 * 314 * 4]; tex T; volatile float sink;
void (*volatile SL)(const tex *, int, int, float, float, int, float *) = sample_level;
void entry(void) {
    tex *volatile tp = &T; tp->img[0][0] = img; tp->w[0][0] = tp->h[0][0] = 314; tp->wrap_s = tp->wrap_t = GL_CLAMP_TO_EDGE;
    float o[4];
    for (int y = 0; y < 16; y++) for (int x = 0; x < 64; x++) { SL(&T, 0, 0, (x + 0.5f) / 241.f, (y + 0.5f) / 241.f, 1, o); sink = o[0] + o[3]; }
    __asm__ volatile("bkpt #0");
}
H2
} > "$H/h.c"
LG=$(arm-none-eabi-gcc -mcpu=cortex-a5 -mfpu=neon-vfpv4 -mfloat-abi=hard -print-libgcc-file-name)
for v in neon scalar; do f=""; [ $v = scalar ] && f=-DNGL_NO_NEON
  clang -target armv7a-none-eabi -mcpu=cortex-a5 -mfpu=neon-vfpv4 -mfloat-abi=hard -O2 -ffp-contract=off -ffreestanding $f -c "$H/h.c" -o "$H/h_$v.o"
  arm-none-eabi-ld -Ttext=0x10000 -e entry -o "$H/h_$v.elf" "$H/h_$v.o" "$LG" 2>/dev/null; done
for v in neon scalar; do echo "== $v"; "${PYTHON:-python3}" -I "$here/count.py" "$H/h_$v.elf"; done
