#!/bin/bash
# Build the S5L8720X (ARMv6) mach_kernel from this directory.
#
# GNU make and the XNU makefiles cannot cope with the spaces in
# a checkout path that contains spaces, so we build through a
# space-free symlink that points back here. Every artifact still lands
# physically in NT-wo-kernel/build/ (the symlink is only a path alias).
#
#   ./build.sh            # incremental kernel build, log -> build6.log
#   NTK_LINK=/x ./build.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
LINK="${NTK_LINK:-${TMPDIR:-/tmp}/nt-wo-kernel-link}"
LINK="${LINK%/}"
if [ -L "$LINK" ]; then
    [ "$(readlink "$LINK")" = "$HERE" ] || { echo "ERROR: $LINK points elsewhere: $(readlink "$LINK")" >&2; exit 1; }
elif [ -e "$LINK" ]; then
    echo "ERROR: $LINK exists and is not a symlink" >&2; exit 1
else
    ln -s "$HERE" "$LINK"
fi
case "$LINK" in *" "*) echo "ERROR: link path has spaces: $LINK" >&2; exit 1;; esac

# No compiler-rt: XNU ships its own ARM integer helpers in osfmk/arm/crt/
# (__udivsi3, __divdi3, ...), and Xcode's libclang_rt.cc_kext_ios.a has no
# armv6 slice anyway (ld only warned "ignoring file"). CLANG_RT= drops it.

cd "$LINK/n31"
export PWD="$LINK/n31"
exec make -f Makefile.v6 \
    REPO="$LINK" N31="$LINK/n31" BUILD="$LINK/build" \
    LD_WRAPPER="$LINK/n31/tools/ld_wrapper.sh" \
    CLANG_RT= SOURCE="$LINK/xnu" \
    "$@" kernel
