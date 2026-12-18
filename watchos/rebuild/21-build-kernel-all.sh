#!/usr/bin/env bash
# Build the default watchOS 2.2.2 kernel bundle run/xnu_w221_all.bin:
#   build/2.1-kernel (the source of the kernel in service; HEAD src/xnu does not compile, ledger D4)
#   + patches 0016 (bbinj) 0017 (memory pressure / jetsam) 0018 (oslock thread_switch) 0019 (armv7k mk_timer_arm)
#     0020 (getattrlistbulk: CoreFoundation URL directory listing)
#     0021 (tap to wake: a touch on the dark screen becomes HID System Wake Up)
#     0022 (user crash backtrace: the r7 frame chain of a faulting user thread)
#     0023 (tccd gets libn31bb.dylib, like backboardd: tccnosync, D-015)
#     0024 (volume buttons act as the Digital Crown: type-6 scroll events, n31_volcrown=<step>)
#     0025 (abort backtrace: a thread that sends itself SIGABRT prints its r7 caller chain)
#
#   bash rebuild/21-build-kernel-all.sh
#
# The object tree records /private/tmp/b21/src, so the scratch copy is linked there.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
root="$(cd "$repo/.." && pwd)"
work=/private/tmp/n31all
# N31_SERIAL / N31_DEBUG allow a quiet kernel variant; defaults keep the diagnostic console.
BOOTARGS="rd=disk0 serial=${N31_SERIAL:-3} debug=${N31_DEBUG:-0x144} ios_ver=9 n31_native=1 n31_wq_p80=0 n31_board=N27aAP/Watch1,1 n31_armv7k=1 n31_cpusubtype=12 n31_shim_sctl=1 n31_cpu_mhz=684 n31_bbinj=1 n31_volcrown=10 nb06_l2s=1 n31_blitpool=4 n31_avc=1 n31_js_ladder=1${N31_BOOTARGS_EXTRA:+ $N31_BOOTARGS_EXTRA}"   # n31_avc/n31_js_ladder match the release bundle; N31_BOOTARGS_EXTRA adds experiment switches

rm -rf "$work"; mkdir -p "$work"
cp -c -R "$root/build/2.1-kernel" "$work/k"
mkdir -p /private/tmp/b21; ln -sfn "$work/k" /private/tmp/b21/src
mkdir -p "$work/k/build"
ln -sfn "$([ -d "$repo/build/cctools-port" ] && echo "$repo/build/cctools-port" || echo "$root/src/build/cctools-port")" "$work/k/build/cctools-port"
ln -sfn "$([ -d "$repo/build/ld64" ] && echo "$repo/build/ld64" || echo "$root/src/build/ld64")" "$work/k/build/ld64"
ln -sfn ../xnu-obj "$work/k/build/xnu-obj"
cd "$work/k"
for p in 0016-n31-bbinj-backboardd-inject 0017-n31-memorystatus-pressure \
         0018-n31-thread-switch-oslock 0019-n31-armv7k-mk-timer-arm 0020-n31-getattrlistbulk 0021-n31-tap-to-wake 0022-n31-user-crash-backtrace 0023-n31-tccd-inject 0024-n31-volume-crown 0025-n31-abort-backtrace 0026-n31-launchd-msg-census \
         0027-n31-jetsam-app-bands 0028-nb06-pmap-l2-share 0029-n31-copypv-user-fault 0030-n31-blit-driver 0031-n31-blit-userclient 0032-n31-accel-screenoff 0033-n31-blit-irq37 0034-n31-stk-user-fp-bound 0035-n31-watch-bt-product-id \
         0036-n31-dma-page-zero-copy 0037-n31-zero-page-pool 0038-n31-avc-engine 0039-n31-iosurface-planes 0040-n31-vsync-candrop 0041-n31-aks-lock-state 0042-n31-jetsam-ladder 0043-n31-timebase-watchos2 0045-n31-load-context-tls \
         0053-n31-framelog-gate 0054-n31-aks-wrap-keyclass 0055-n31-sysp0-probe 0056-n31-fcntl-lock-timeout \
         0069-n31-blit-slab-align 0070-n31-mp-notify-once; do
    patch -p1 --forward --no-backup-if-mismatch < "$repo/watchos/patches/$p.patch" > /dev/null
done
# N31_EXTRA_PATCHES: more patch files on top, absolute paths separated by ':', for an A/B kernel;
# N31_KOUT: where that kernel goes (the default bundle is left alone)
IFS=: read -r -a extra <<< "${N31_EXTRA_PATCHES:-}"
for p in ${extra[@]+"${extra[@]}"}; do
    patch -p1 --forward --no-backup-if-mismatch < "$p"
done
make -C n31 kernel -j"$(sysctl -n hw.ncpu)" > "$work/build.log" 2>&1 || { tail -20 "$work/build.log"; exit 1; }
python3 -I "$repo/n31/xboot/pack_bundle.py" \
    --kernel "$work/k/build/xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel" \
    --bootargs "$BOOTARGS" --out "${N31_KOUT:-$root/run/xnu_w221_all.bin}"
md5 -q "${N31_KOUT:-$root/run/xnu_w221_all.bin}"
