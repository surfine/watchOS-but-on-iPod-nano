#!/bin/bash
# Build the armv7k compositor shim (libn31ui.dylib) used by the watchOS 2.1 AND watchOS 3.0 lines.
#
# The shim (watchos/shims/caprobe.c) is plain C with no framework headers: every CoreGraphics,
# QuartzCore, UIKit and IOSurface entry point is resolved with dlopen/dlsym at runtime, so the
# same source builds for watchOS 2.1 (13S661) and watchOS 3.0 (14S281a) unchanged.
#
# The link needs an armv7k libSystem.B.dylib. Apple's modern ld64 refuses -arch armv7k, so we
# use the project's own ld64 (build/ld64/bin/arm-apple-darwin11-ld) and link the stub the way
# n31/sdk/build_stubs.sh does (install_name /usr/lib/system/libsystem_kernel.dylib is
# grandfathered, then the LC_ID_DYLIB is rewritten to /usr/lib/libSystem.B.dylib).
#
# Usage: ./build-shim-armv7k.sh [caprobe.c] [out.dylib]
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/.." && pwd)"
src="${1:-$here/shims/caprobe.c}"
out="${2:-$here/../../run/re/libn31ui_w3.dylib}"
LD="${N31_LD_BIN:-$repo/build/ld64/bin/arm-apple-darwin11-ld}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

[ -x "$LD" ] || { echo "missing ld64: $LD (build it with n31/tools/build_ld64.sh)"; exit 1; }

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
void qsort(void *b, unsigned long n, unsigned long s, int (*c)(const void*, const void*)) {}
void abort(void) { for(;;){} }
void __assert_rtn(const char *a, const char *b, int c, const char *d) { for(;;){} }
STUB

clang -target armv7k-apple-ios9.0 -O2 -Wno-builtin-requires-header -c "$work/stub.c" -o "$work/stub.o" 2>/dev/null
"$LD" -arch armv7k -dylib -ios_version_min 9.0 \
    -install_name /usr/lib/system/libsystem_kernel.dylib "$work/stub.o" -o "$work/libSystem.B.dylib"
install_name_tool -id /usr/lib/libSystem.B.dylib "$work/libSystem.B.dylib"

clang -target armv7k-apple-ios9.0 -O2 -ffixed-r9 -fno-stack-protector ${CAP_HOOKS:+-DCAP_HOOKS=$CAP_HOOKS} -c "$src" -o "$work/caprobe.o"
mkdir -p "$(dirname "$out")"
set +e
"$LD" -arch armv7k -dylib -ios_version_min 9.0 \
    -install_name /usr/lib/libn31ui.dylib \
    "$work/caprobe.o" "$work/libSystem.B.dylib" -o "$out" 2>&1 | grep -v 'static initializer'
ldrc=${PIPESTATUS[0]}
set -e
if [ "$ldrc" != "0" ]; then
    echo "LINK FAILED (rc=$ldrc): the old $out was NOT replaced" >&2
    exit 1
fi
file "$out"
otool -L "$out" | head -4
echo "built $out"
# Record the exact source state (INTENT-LEDGER D). Fails the build if it cannot.
bash "$here/rebuild/provenance.sh" "$out" "CAP_HOOKS=${CAP_HOOKS:-} watchos/build-shim-armv7k.sh ${1:-} <out>"
