#!/bin/bash
# 23-build-bluetool.sh -- build the N31 BlueTool replacement (n31/tools/n31_bluetool_xpc.c) for
# watchOS 2.2.2 (armv7k) into run/re/BlueTool.
#
# watchOS's own /usr/sbin/BlueTool knows no BCM2076B1 and fails BTServer's "boot" script
# (result 10, then "Couldn't find a platform / chipset / firmware combination"; bt3). This one
# answers com.apple.BlueTool's XPC scripts itself: HCI reset, BD_ADDR, 750000 baud, and the
# PatchRAM upload when /usr/share/firmware/bluetooth/bcm2076b1_patchram.hcd exists (it never
# ships with this repo; without it the upload is skipped, which is all the emulator needs).
# Install it through N31_OVERLAY at usr/sbin/BlueTool (executable bit kept).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; repo="$(cd "$here/../.." && pwd)"; root="$(cd "$repo/.." && pwd)"
LD="${N31_LD_BIN:-$repo/build/ld64/bin/arm-apple-darwin11-ld}"
[ -x "$LD" ] || { echo "missing ld64: $LD (build it with n31/tools/build_ld64.sh)" >&2; exit 1; }
work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT
# libSystem stub for linking only; the guest binds the real libSystem.B.dylib.
cat > "$work/stub.c" <<'STUB'
void *dlsym(void *h, const char *s) { return 0; }
int strcmp(const char *a, const char *b) { return 0; }
void _exit(int s) { for (;;); }
void *memcpy(void *d, const void *s, unsigned long n) { return d; }
void *memset(void *d, int c, unsigned long n) { return d; }
int memcmp(const void *a, const void *b, unsigned long n) { return 0; }
unsigned long strlen(const char *s) { return 0; }
void stub_binder(void) __asm__("dyld_stub_binder"); void stub_binder(void) {}
STUB
CW="-target armv7k-apple-ios9.0 -O2 -Wno-incompatible-sysroot"
clang $CW -Wno-incompatible-library-redeclaration -Wno-builtin-requires-header -c "$work/stub.c" -o "$work/stub.o"
"$LD" -arch armv7k -dylib -ios_version_min 9.0 -install_name /usr/lib/system/libsystem_kernel.dylib "$work/stub.o" -o "$work/libSystem.B.dylib"
install_name_tool -id /usr/lib/libSystem.B.dylib "$work/libSystem.B.dylib"
# -marm: the file's inline asm (__start, svc) is ARM; -e _main: dyld (LC_MAIN) calls main itself,
# the raw __start would read argc from the wrong stack slot.
clang $CW -marm -fno-stack-protector -c "$repo/n31/tools/n31_bluetool_xpc.c" -o "$work/bt.o"
mkdir -p "$root/run/re"
"$LD" -arch armv7k -ios_version_min 9.0 -e _main "$work/bt.o" "$work/libSystem.B.dylib" -o "$root/run/re/BlueTool"
ldid -S "$root/run/re/BlueTool"
echo "== built $root/run/re/BlueTool ($(stat -f %z "$root/run/re/BlueTool") bytes)"
