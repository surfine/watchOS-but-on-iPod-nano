#!/bin/bash
# Build a GenericBooter uImage for QEMU realview-eb + arm1176 that carries the
# ARM_RVEB_V6 mach_kernel and our RealView-EB Apple device tree.
#
# Method: darwin-on-arm wiki "Building-Darwin" (GenericBooter + DeviceTrees +
# image3maker + dtc-AppleDeviceTree + qemu realview). The upstream clones in
# prior-art/ stay pristine; this script copies them to a space-free scratch
# dir and applies our patches there:
#   patches/0012  GenericBooter: ARM1176 + RealView-EB board (text 0x05000040,
#                 CP15 barriers instead of ISB/DSB)
#   patches/0013  dtc-AppleDeviceTree: 32-bit fields on a 64-bit host
# plus realview-eb/devicetree.dtsi (EB DT) and tools/mkimage (no u-boot-tools).
#
#   realview-eb/build-booter.sh [path/to/mach_kernel]
# Output: realview-eb/out/{uImage,GenericBooter.elf,RealView-EB.devicetree}
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd -P)"
P="$HERE/prior-art"
OUT="$HERE/realview-eb/out"
# Kbuild uses $(CURDIR), the real path, so a symlink is not enough with the
# spaces in our path: build in a scratch copy.
SCR="${TMPDIR:-/tmp}/nt-rveb-booter"; SCR="${SCR//\/\//\/}"
case "$SCR" in *" "*) echo "ERROR: scratch path has spaces: $SCR" >&2; exit 1;; esac
KERNEL="${1:-$HERE/build/xnu-obj6/DEVELOPMENT_ARM_ARM_RVEB_V6/mach_kernel}"
[ -f "$KERNEL" ] || { echo "ERROR: no kernel at $KERNEL (run ./build.sh XNU_MACHINE=ARM_RVEB_V6)" >&2; exit 1; }
mkdir -p "$OUT" "$SCR"

for r in GenericBooter dtc-AppleDeviceTree image3maker; do
    rsync -a --delete --exclude .git "$P/$r/" "$SCR/$r/"
done
patch -s -d "$SCR/GenericBooter" -p1 < "$HERE/patches/0012-QEMU-GenericBooter-arm1176-realview-eb.patch"
patch -s -d "$SCR/dtc-AppleDeviceTree" -p1 < "$HERE/patches/0013-QEMU-dtc-AppleDeviceTree-32bit-fields.patch"
make -s -C "$SCR/image3maker" >/dev/null
make -s -C "$SCR/dtc-AppleDeviceTree" dtc CFLAGS="-g -O0 -fPIC -w" LDFLAGS= >/dev/null 2>&1

# Device tree (Apple flattened format).
clang -E -P -nostdinc -I"$P/DeviceTrees/Include" -undef -x assembler-with-cpp \
    "$HERE/realview-eb/devicetree.dtsi" -o "$SCR/eb.p"
"$SCR/dtc-AppleDeviceTree/dtc" -O dtb -o "$OUT/RealView-EB.devicetree" "$SCR/eb.p" 2>/dev/null

# Image3 wrappers. No ramdisk: a 16-byte image whose tag GenericBooter does not
# look for, so no "RAMDisk" memory-map range is created.
G="$SCR/GenericBooter"
I3="$SCR/image3maker/image3maker"
"$I3" -t krnl -f "$KERNEL" -o "$G/images/Mach.img3" >/dev/null
"$I3" -t dtre -f "$OUT/RealView-EB.devicetree" -o "$G/images/DeviceTree.img3" >/dev/null
head -c 16 /dev/zero > "$SCR/none.bin"
"$I3" -t none -f "$SCR/none.bin" -o "$G/images/Ramdisk.img3" >/dev/null

cat > "$G/.config" <<'EOF'
CONFIG_PROC_ARM1176JZFS=y
CONFIG_BOARD_ARM_REALVIEW_EB=y
CONFIG_DT_SUPPORT_APPLE_FDT=y
EOF
cd "$G"
export PWD="$G"
(yes "" || true) | make CROSS_COMPILE=arm-none-eabi- oldconfig >/dev/null 2>&1
# GCC >= 7 fuses malloc+memset into calloc, which this booter's libc lacks.
PATH="$HERE/tools:$PATH" make CROSS_COMPILE=arm-none-eabi- \
    KCFLAGS="-fno-builtin-malloc -fno-builtin-calloc" 2>&1 | grep -E "^uImage|error" || true
cp uImage "$OUT/uImage"; cp vmlinux "$OUT/GenericBooter.elf"
rm -rf "$SCR"
ls -la "$OUT"
