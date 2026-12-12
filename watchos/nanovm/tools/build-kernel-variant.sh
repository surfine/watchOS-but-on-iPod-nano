#!/usr/bin/env bash
# Build one A/B kernel bundle the way nano7-watchos/src/watchos/rebuild/21-build-kernel-all.sh
# builds run/xnu_w221_all.bin (2.1-kernel + 0016..0024), plus extra NanoVM patches, in a
# private scratch copy with its own object tree. Never touches nano7-watchos/{src,build,run}.
#
#   bash tools/build-kernel-variant.sh <workdir> <out.bin> [patch ...]
#   NVM_BOOTARGS_EXTRA="nvmp=10"  appended to the default boot-args
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
n7="${N7_ROOT:-$(cd "$here/../../../.." && pwd)}"
work="${1:?workdir}"; out="${2:?out.bin}"; shift 2
BOOTARGS="rd=disk0 serial=3 debug=0x144 ios4=0 ios_ver=9 fips_mode=0 n31_native=1 n31_wq_p80=0 n31_board=N27AAP/Watch1,1 n31_armv7k=1 n31_cpusubtype=12 n31_shim_sctl=1 n31_cpu_mhz=684 n31_bbinj=1 n31_volcrown=10${NVM_BOOTARGS_EXTRA:+ $NVM_BOOTARGS_EXTRA}"
case "$work" in *nano7-watchos*) echo "refusing workdir inside nano7-watchos"; exit 2;; esac
rm -rf "$work"; mkdir -p "$work/k/build"
cp -c -R "$n7/build/2.1-kernel/xnu" "$n7/build/2.1-kernel/n31" "$n7/build/2.1-kernel/nokextd" "$work/k/"
ln -sfn "$n7/src/build/cctools-port" "$work/k/build/cctools-port"
ln -sfn "$n7/src/build/ld64" "$work/k/build/ld64"
cd "$work/k"
for p in 0016-n31-bbinj-backboardd-inject 0017-n31-memorystatus-pressure 0018-n31-thread-switch-oslock \
         0019-n31-armv7k-mk-timer-arm 0020-n31-getattrlistbulk 0021-n31-tap-to-wake \
         0022-n31-user-crash-backtrace 0023-n31-tccd-inject 0024-n31-volume-crown; do
    patch -p1 --forward --no-backup-if-mismatch < "$n7/src/watchos/patches/$p.patch" > /dev/null
done
for p in "$@"; do patch -p1 --forward --no-backup-if-mismatch < "$p"; done
nice -n 10 make -C n31 kernel -j4 > "$work/build.log" 2>&1 || { tail -30 "$work/build.log"; exit 1; }
k="$work/k/build/xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel"
python3 -I "$n7/src/n31/xboot/pack_bundle.py" --kernel "$k" --bootargs "$BOOTARGS" --out "$out"
echo "kernel $(stat -f %z "$k") B sha256 $(shasum -a 256 "$k" | cut -c1-64)"
echo "bundle $(stat -f %z "$out") B sha256 $(shasum -a 256 "$out" | cut -c1-64)"
echo "bootargs: $BOOTARGS"
