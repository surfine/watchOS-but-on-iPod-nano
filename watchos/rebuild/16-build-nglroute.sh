#!/usr/bin/env bash
# Build the NanoGLES routed guest dylib: caprobe.c + nanogles/guest/ng_route.c +
# the software GLES2 (sw/ngl.c) and GLSL compiler (sw/ngsl.c).
#
#   bash rebuild/16-build-nglroute.sh
#
# Produces run/re/libn31ui_nglr.dylib with the same CAP_HOOKS mask as the pinned
# 2.2.2 shim (0x8F28007f). ng_route does nothing unless the process is Carousel
# AND /var/mobile/n31_probe contains "nglr" (ADR-007), so with the flag absent
# the dylib behaves like the baseline shim plus dead code.
#
# Arm it together with a makeface style, e.g.:
#   bash rebuild/03-install-shim.sh <image.hfs> run/re/libn31ui_nglr.dylib "" "mode=makeface=3 nglr"
#
# Nothing here touches libn31ui_w22u.dylib, so the 08-regress.py pins stay valid.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
root="$(cd "$repo/.." && pwd)"
LD="${N31_LD_BIN:-$repo/build/ld64/bin/arm-apple-darwin11-ld}"
# Bit 0x02 (CAP's UIApplication sendEvent: hook) is off: it predates native touch delivery (F-018)
# and turned touches into synthetic honeycomb icon taps even while the face switcher was up, so a
# swipe there launched Stopwatch (sw3). Native touches now reach Carousel's windows on their own.
mask="${CAP_HOOKS:-0x8F28007d}"
out="${NGLR_OUT:-$root/run/re/libn31ui_nglr.dylib}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
ng="$repo/watchos/nanogles"

[ -x "$LD" ] || { echo "missing ld64: $LD (build it with n31/tools/build_ld64.sh)" >&2; exit 1; }

# Link-time stand-in for libSystem: only the names matter, the guest's real
# libSystem provides the code. Every libc/libm function ngl/ngsl import is here.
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
int mkdir(const char *p, unsigned short m) { return -1; }
int *__error(void) { return 0; }
int fsync(int fd) { return 0; }
unsigned long long mach_absolute_time(void) { return 0; }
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
float acosf(float x) { return 0; }
float asinf(float x) { return 0; }
float atanf(float x) { return 0; }
float atan2f(float y, float x) { return 0; }
float ceilf(float x) { return 0; }
float floorf(float x) { return 0; }
float cosf(float x) { return 0; }
float sinf(float x) { return 0; }
float tanf(float x) { return 0; }
float expf(float x) { return 0; }
float exp2f(float x) { return 0; }
float logf(float x) { return 0; }
float log2f(float x) { return 0; }
float powf(float x, float y) { return 0; }
long long llroundf(float x) { return 0; }
float strtof(const char *s, char **e) { return 0; }
int atoi(const char *s) { return 0; }
char *strcpy(char *d, const char *s) { return d; }
char *strncpy(char *d, const char *s, unsigned long n) { return d; }
char *__strcpy_chk(char *d, const char *s, unsigned long n) { return d; }
char *__strcat_chk(char *d, const char *s, unsigned long n) { return d; }
void __assert_rtn(const char *a, const char *b, int c, const char *d) { for(;;){} }
int bootstrap_look_up(unsigned bp, const char *n, unsigned *sp) { return 0; }
void *xpc_connection_create_mach_service(const char *n, void *q, unsigned long long f) { return 0; }
void xpc_connection_send_message(void *c, void *m) {}
void xpc_connection_send_message_with_reply(void *c, void *m, void *q, void *h) {}
void *xpc_connection_send_message_with_reply_sync(void *c, void *m) { return 0; }
const char *xpc_connection_get_name(void *c) { return 0; }
void xpc_connection_cancel(void *c) {}
int access(const char *p, int f) { return 0; }
int execve(const char *p, char *const a[], char *const e[]) { return 0; }
int unlink(const char *p) { return 0; }
int rename(const char *a, const char *b) { return 0; }
int kill(int p, int s) { return 0; }
unsigned sleep(unsigned s) { return 0; }
void xpc_connection_set_event_handler(void *c, void *h) {}
char _NSConcreteStackBlock[128];
char _NSConcreteGlobalBlock[128];
STUB


echo "== building libSystem stub"
clang -target armv7k-apple-ios9.0 -O2 -Wno-builtin-requires-header -Wno-incompatible-library-redeclaration -c "$work/stub.c" -o "$work/stub.o"
"$LD" -arch armv7k -dylib -ios_version_min 9.0 \
    -install_name /usr/lib/system/libsystem_kernel.dylib "$work/stub.o" -o "$work/libSystem.B.dylib"
install_name_tool -id /usr/lib/libSystem.B.dylib "$work/libSystem.B.dylib"
# VideoToolbox / CoreMedia stubs (vidlog's decoder probe, D-022): bound by their real install names.
for fw in VideoToolbox CoreMedia; do
    case $fw in
        VideoToolbox) echo 'int VTDecompressionSessionCreate(void *a, void *b, void *c, void *d, const void *e, void **f) { return 0; } void VTDecompressionSessionInvalidate(void *s) {}' ;;
        CoreMedia) echo 'unsigned CMFormatDescriptionGetMediaSubType(void *f) { return 0; } int CMVideoFormatDescriptionCreate(void *a, unsigned c, int w, int h, void *e, void **o) { return 0; }' ;;
    esac > "$work/stub_$fw.c"
    clang -target armv7k-apple-ios9.0 -O2 -c "$work/stub_$fw.c" -o "$work/stub_$fw.o"
    "$LD" -arch armv7k -dylib -ios_version_min 9.0 -install_name /System/Library/Frameworks/$fw.framework/$fw \
        "$work/stub_$fw.o" "$work/libSystem.B.dylib" -o "$work/$fw.dylib"
done

CF="-target armv7k-apple-ios9.0 -O2 -ffixed-r9 -fno-stack-protector -Wall -Wextra -Wno-unused-parameter"
echo "== compiling (CAP_HOOKS=$mask)"
clang $CF -DCAP_HOOKS="$mask" -c "$repo/watchos/shims/caprobe.c" -o "$work/caprobe.o"
clang $CF -I "$ng/sw" -c "$ng/sw/ngl.c" -o "$work/ngl.o"
clang $CF -I "$ng/sw" -c "$ng/sw/ngsl.c" -o "$work/ngsl.o"
# Shader AOT (tools/ngsl_aotgen.c): link the generated file when present. It is built
# from Apple-derived shader sources, so it lives under run/ (local only), never in git.
aot_src="${NGSL_AOT_SRC:-$repo/../run/re/ngsl_aot_gen.c}"; aot_obj=""
if [ -f "$aot_src" ]; then
    clang $CF -I "$ng/sw" -c "$aot_src" -o "$work/ngsl_aot.o"
    aot_obj="$work/ngsl_aot.o"
    echo "== shader AOT: $aot_src ($(grep -c '^static int aot_' "$aot_src") programs)"
fi
# NB-05 precompiled shaders (sw/ngsl_cache.c, FORMAT.md in NanoBridge/nb05-shader-aot): the loader
# accepts a blob only if its converter id equals the SHA-256 of these four files, computed here.
# The blob (ngsl_cachegen output) is Apple-derived, so it lives under run/ (local only), never in git.
cid="$(cat "$ng/sw/ngsl.h" "$ng/sw/ngsl.c" "$ng/sw/ngsl_cache.h" "$ng/sw/ngsl_cache.c" | shasum -a 256 | cut -d' ' -f1)"
clang $CF -DNGSL_CONVERTER_SHA="\"$cid\"" -I "$ng/sw" -c "$ng/sw/ngsl_cache.c" -o "$work/ngsl_cache.o"
cache_obj="$work/ngsl_cache.o"
blob_src="${NGSL_CACHE_BLOB_C:-$repo/../run/re/ngsl_cache_blob.c}"
if [ -f "$blob_src" ]; then
    clang $CF -I "$ng/sw" -c "$blob_src" -o "$work/ngsl_blob.o"
    cache_obj="$cache_obj $work/ngsl_blob.o"
    echo "== precompiled shaders: $blob_src (converter $cid)"
fi
# objc_msgSend is called through an exact typed signature per call site.
clang $CF -fblocks -Wno-cast-function-type-mismatch -I "$ng/sw" -c "$ng/guest/ng_route.c" -o "$work/ng_route.o"
clang $CF -c "$ng/guest/ng_blit.c" -o "$work/ng_blit.o"
clang $CF -c "$ng/guest/ng_avc.c" -o "$work/ng_avc.o"
clang $CF -I "$ng/sw" -c "$ng/guest/ng_mbx.c" -o "$work/ng_mbx.o"

mkdir -p "$(dirname "$out")"
echo "== linking $out"
set +e
"$LD" -arch armv7k -dylib -ios_version_min 9.0 \
    -install_name /usr/lib/libn31ui.dylib \
    "$work/caprobe.o" "$work/ng_route.o" "$work/ng_blit.o" "$work/ng_avc.o" "$work/ng_mbx.o" "$work/ngl.o" "$work/ngsl.o" $aot_obj $cache_obj \
    "$work/libSystem.B.dylib" "$work/VideoToolbox.dylib" "$work/CoreMedia.dylib" -o "$out" 2>&1 | grep -v 'static initializer'
ldrc=${PIPESTATUS[0]}
set -e
if [ "$ldrc" != "0" ]; then
    echo "LINK FAILED (rc=$ldrc): $out was NOT replaced" >&2
    exit 1
fi
file "$out"
echo "   $out  $(stat -f%z "$out") bytes  md5 $(md5 -q "$out")"
bash "$(dirname "$0")/provenance.sh" "$out" "CAP_HOOKS=$mask watchos/rebuild/16-build-nglroute.sh $*"

# backboardd gets its own small library (kernel n31_bbinj=1 inserts /usr/lib/libn31bb.dylib).
bbout="$(dirname "$out")/libn31bb.dylib"
clang $CF -Wno-cast-function-type-mismatch -c "$ng/guest/ng_orient.c" -o "$work/ng_orient.o"
"$LD" -arch armv7k -dylib -ios_version_min 9.0 -install_name /usr/lib/libn31bb.dylib \
    "$work/ng_orient.o" "$work/ng_avc.o" "$work/libSystem.B.dylib" -o "$bbout"

echo "   $bbout  $(stat -f%z "$bbout") bytes  md5 $(md5 -q "$bbout")"
