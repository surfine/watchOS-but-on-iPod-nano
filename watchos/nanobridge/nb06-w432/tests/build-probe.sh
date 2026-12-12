#!/bin/bash
# Build nb06_probe (static armv7k, ad-hoc signed) and a throw-away 4.3.2 image
# clone with the probe installed over /usr/libexec/finish_demo_restore.
# launchd spawns that path once as a boot task and aborts the boot if the
# binary has no code-signing identity, so the probe is signed ad hoc with the
# identifier com.apple.finish_demo_restore.
#   tests/build-probe.sh <base-image> <out-image>
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
base=${1:?base image}; out=${2:?out image}
w=/private/tmp/nb06
LD="${LD:?set LD to arm-apple-darwin11-ld (built by watchos/rebuild/01-build-core.sh)}"
CF="-arch armv7k -mwatchos-version-min=4.0"
clang $CF -O1 -ffreestanding -fno-builtin -fno-stack-protector -c "$here/nb06_probe.c" -o $w/probe.o 2>/dev/null
clang $CF -c "$here/sys_armv7k.s" -o $w/sys.o 2>/dev/null
"$LD" -arch armv7k -static -e start -watchos_version_min 4.0 -o $w/nb06_probe $w/probe.o $w/sys.o
codesign -s - -i com.apple.finish_demo_restore -f $w/nb06_probe
cp -c "$base" "$out"
dev=$(diskutil image attach --noMount "$out" | grep -o '/dev/disk[0-9]*' | head -1)
mkdir -p $w/mnt
diskutil mount -mountPoint $w/mnt "$dev" >/dev/null
cat $w/nb06_probe > $w/mnt/usr/libexec/finish_demo_restore   # keeps owner and mode of the original file
rm -f $w/mnt/private/var/nb06-probe.txt
sync
diskutil unmount $w/mnt >/dev/null
diskutil unmountDisk "$dev" >/dev/null
shasum -a 256 $w/nb06_probe "$out"
