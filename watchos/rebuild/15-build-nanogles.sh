#!/usr/bin/env bash
# Build the NanoGLES guest probe dylib: caprobe.c + nanogles/guest/ng_probe.c.
#
#   bash rebuild/15-build-nanogles.sh [<repo-root>]
#
# Produces run/re/libn31ui_ngprobe.dylib. It uses the SAME CAP_HOOKS mask as the
# known-good 2.2.2 shim (0x8F28007f) so its behaviour matches the pinned baseline
# exactly, and adds one thing: when the guest carries /var/mobile/n31_probe
# containing "ngles", ng_probe runs a typed EAGL/GLES/ABI probe on its own thread.
#
# Nothing here replaces or rebuilds libn31ui_w22u.dylib, so the checksums pinned
# by 08-regress.py are untouched.
#
# Install and arm it with:
#   bash rebuild/03-install-shim.sh <image.hfs> run/re/libn31ui_ngprobe.dylib "" mode=ngles
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
root="$(cd "$repo/.." && pwd)"
LD="${N31_LD_BIN:-$repo/build/ld64/bin/arm-apple-darwin11-ld}"
mask="${CAP_HOOKS:-0x8F28007f}"
out="$root/run/re/libn31ui_ngprobe.dylib"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

[ -x "$LD" ] || { echo "missing ld64: $LD (build it with n31/tools/build_ld64.sh)" >&2; exit 1; }

cat > "$work/stub.c" <<'STUB'
void stub_binder(void) __asm__("dyld_stub_binder"); void stub_binder(void) {}
void _exit(int c) { for(;;){} }
void exit(int c) { for(;;){} }
int printf(const char *f, ...) { return 0; }
int fprintf(void *s, const char *f, ...) { return 0; }
int snprintf(char *b, unsigned long sz, const char *f, ...) { return 0; }
void *__stderrp;
void *__stdoutp;
int strcmp(const char *a, const char *b) { return 0; }
int strncmp(const char *a, const char *b, unsigned long n) { return 0; }
unsigned long strlen(const char *s) { return 0; }
char *strchr(const char *s, int c) { return 0; }
char *strstr(const char *a, const char *b) { return 0; }
const char *getenv(const char *n) { return 0; }
const char *getprogname(void) { return 0; }
void *dlopen(const char *p, int m) { return 0; }
void *dlsym(void *h, const char *s) { return 0; }
void *malloc(unsigned long n) { return 0; }
void *calloc(unsigned long a, unsigned long b) { return 0; }
void *realloc(void *p, unsigned long n) { return 0; }
void free(void *p) {}
void *memcpy(void *d, const void *s, unsigned long n) { return d; }
void *memmove(void *d, const void *s, unsigned long n) { return d; }
void *memset(void *d, int c, unsigned long n) { return d; }
void memset_pattern16(void *b, const void *p, unsigned long n) {}
void *__memcpy_chk(void *d, const void *s, unsigned long n, unsigned long dl) { return d; }
void *__memset_chk(void *d, int c, unsigned long n, unsigned long dl) { return d; }
int memcmp(const void *a, const void *b, unsigned long n) { return 0; }
void *memchr(const void *s, int c, unsigned long n) { return 0; }
unsigned long wcslen(const int *s) { return 0; }
int inet_pton(int af, const char *src, void *dst) { return 0; }
int gettimeofday(void *tv, void *tz) { return 0; }
unsigned int __umodsi3(unsigned int a, unsigned int b) { return 0; }
unsigned int __udivsi3(unsigned int a, unsigned int b) { return 0; }
unsigned long long __udivdi3(unsigned long long a, unsigned long long b) { return 0; }
unsigned long long __umoddi3(unsigned long long a, unsigned long long b) { return 0; }
void bzero(void *d, unsigned long n) {}
int open(const char *p, int f, ...) { return -1; }
long read(int fd, void *b, unsigned long n) { return -1; }
long write(int fd, const void *b, unsigned long n) { return -1; }
int close(int fd) { return 0; }
int fstat(int fd, void *st) { return -1; }
long time(long *t) { return 0; }
void *gmtime_r(const long *t, void *tm) { return 0; }
int pthread_mutex_init(void *m, const void *a) { return 0; }
int pthread_mutex_lock(void *m) { return 0; }
int pthread_mutex_unlock(void *m) { return 0; }
int pthread_create(void *a, const void *b, void *(*c)(void *), void *d) { return 0; }
int usleep(unsigned int u) { return 0; }
int getpid(void) { return 0; }
void qsort(void *b, unsigned long n, unsigned long s, int (*c)(const void*, const void*)) {}
void abort(void) { for(;;){} }
void __assert_rtn(const char *a, const char *b, int c, const char *d) { for(;;){} }
STUB

echo "== building libSystem stub"
clang -target armv7k-apple-ios9.0 -O2 -Wno-builtin-requires-header -c "$work/stub.c" -o "$work/stub.o"
"$LD" -arch armv7k -dylib -ios_version_min 9.0 \
    -install_name /usr/lib/system/libsystem_kernel.dylib "$work/stub.o" -o "$work/libSystem.B.dylib"
install_name_tool -id /usr/lib/libSystem.B.dylib "$work/libSystem.B.dylib"

echo "== compiling caprobe.c + ng_probe.c (CAP_HOOKS=$mask)"
clang -target armv7k-apple-ios9.0 -O2 -ffixed-r9 -fno-stack-protector \
    -DCAP_HOOKS="$mask" -Wall -Wextra -Wno-unused-parameter \
    -c "$repo/watchos/shims/caprobe.c" -o "$work/caprobe.o"
# The portable NanoGLES core is compiled INTO the probe dylib so the software path
# can be exercised on the target architecture (§15.1).
for f in core/ng_ops.c core/ng_checked.c core/ng_glsl.c backend/ng_soft.c core/ng_surface.c guest/ng_selftest.c guest/ng_eagl.c; do
    obj="$(basename "$f" .c).o"
    clang -target armv7k-apple-ios9.0 -O2 -ffixed-r9 -fno-stack-protector \
        -Wall -Wextra -Wno-unused-parameter -I "$repo/watchos/nanogles/include" \
        -c "$repo/watchos/nanogles/$f" -o "$work/$obj"
done

# -Wno-cast-function-type-mismatch: objc_msgSend must be called through an exact
# typed signature per call site (the Objective-C "dictum"); casting the generic
# pointer to that signature is the documented idiom, not a type error to hide.
clang -target armv7k-apple-ios9.0 -O2 -ffixed-r9 -fno-stack-protector \
    -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type-mismatch \
    -c "$repo/watchos/nanogles/guest/ng_probe.c" -o "$work/ng_probe.o"

mkdir -p "$(dirname "$out")"
echo "== linking $out"
set +e
"$LD" -arch armv7k -dylib -ios_version_min 9.0 \
    -install_name /usr/lib/libn31ui.dylib \
    "$work/caprobe.o" "$work/ng_probe.o" \
    "$work/ng_ops.o" "$work/ng_checked.o" "$work/ng_glsl.o" "$work/ng_soft.o" "$work/ng_selftest.o" "$work/ng_surface.o" "$work/ng_eagl.o" \
    "$work/libSystem.B.dylib" -o "$out" 2>&1 | grep -v 'static initializer'
ldrc=${PIPESTATUS[0]}
set -e
if [ "$ldrc" != "0" ]; then
    echo "LINK FAILED (rc=$ldrc): $out was NOT replaced" >&2
    exit 1
fi
file "$out"
echo "   $out  $(stat -f%z "$out") bytes  md5 $(md5 -q "$out")"
bash "$(dirname "$0")/provenance.sh" "$out" "watchos/rebuild/15-build-nanogles.sh $*"
echo "next: bash rebuild/03-install-shim.sh <image.hfs> $out '' mode=ngles"
