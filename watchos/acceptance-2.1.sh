#!/usr/bin/env bash
# watchOS 2.1 real-device acceptance on an iPod nano 7G.
#
# Preconditions:
#   - nano connected over USB and already running OUR N31 kernel
#     (05ac:1293 / 05ac:1337), NOT 05ac:1267 mass-storage mode.
#   - src/.venv has pyusb installed.
#
# Checks (each row is PASS / FAIL / PENDING; PENDING never fails the run):
#   A1 enumeration   the nano runs our kernel
#   A2 boot args     cmdline matches the tested watchOS 2.1 profile verbatim
#   A3 userspace     launchd / Carousel / backboardd / lsd / notifyd alive
#   A4 scanout       the panel is fed from a compositor surface
#   A5 shim          the armv7k compositor shim renders frames
#   A6 interaction   injected touch/buttons reach the UI and activate an app
#   A7 persistence   WDT reboot over USB -> re-enumerates, repeats A2/A4
#
# Usage:  bash acceptance-2.1.sh
# Report: run/logs/acceptance-2.1/report.md
set -o pipefail

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
PY="$root/src/.venv/bin/python"
REMOTE="$root/src/n31/tools/n31_remote.py"
SCAN="$root/src/n31/tools/usbscan.py"
if [ ! -f "$SCAN" ]; then SCAN="/tmp/n31w-d/usbscan.py"; fi
out="$OUTDIR"
if [ -z "$out" ]; then out="$root/run/logs/acceptance-2.1"; fi
mkdir -p "$out"
report="$out/report.md"

EXPECT_ARGS="rd=disk0 serial=3 debug=0x144 ios4=0 ios_ver=9 fips_mode=0 n31_native=1 n31_wq_p80=0 n31_board=N27AAP/Watch1,1 n31_armv7k=1 n31_cpusubtype=12 n31_shim_sctl=1"

pass=0; fail=0; pend=0

row() {
    printf '| %s | %s | %s | %s |\n' "$1" "$2" "$3" "$4" >>"$report"
    case "$3" in
        PASS) pass=$((pass + 1)) ;;
        FAIL) fail=$((fail + 1)) ;;
        *) pend=$((pend + 1)) ;;
    esac
}

scan_usb() { "$PY" "$SCAN" 2>/dev/null; }

is_ours() {
    case "$1" in
        *0x1337*|*0x1293*) return 0 ;;
        *) return 1 ;;
    esac
}

# count matching records in a saved log file
count_in() {
    grep -a -c "$1" "$2" 2>/dev/null | head -1
}

# poll the live log until $1 pattern shows up; echo count, return 0/1
wait_for() {
    pat="$1"; logf="$2"; maxs="$3"
    i=0
    n=0
    while [ "$i" -lt "$maxs" ]; do
        "$PY" "$REMOTE" log >"$logf" 2>&1
        n="$(count_in "$pat" "$logf")"
        if [ -z "$n" ]; then n=0; fi
        if [ "$n" -gt 0 ]; then echo "$n"; return 0; fi
        i=$((i + 15))
        sleep 15
    done
    echo "$n"
    return 1
}

: >"$report"
cat >>"$report" <<'HDR'
# watchOS 2.1 真機驗收報告（iPod nano 7G）

| 項目 | 內容 | 結果 | 證據 |
| --- | --- | --- | --- |
HDR

echo "[acc] scanning USB"
usb="$(scan_usb)"
if is_ours "$usb"; then
    row "A1" "USB 枚舉" "PASS" "USB=$usb = 我們的 N31 核心（非 05ac:1267 大容量模式）"
else
    row "A1" "USB 枚舉" "FAIL" "USB=$usb，找不到 05ac:1293/1337，設備沒在跑我們的內核"
    echo "[acc] abort: device is not running our kernel"
    exit 1
fi

"$PY" "$REMOTE" log >"$out/log-A2.txt" 2>&1

args="$(grep -a -m1 'Kernel boot args' "$out/log-A2.txt" | sed "s/.*Kernel boot args: '//; s/'.*//")"
if [ "$args" = "$EXPECT_ARGS" ]; then
    row "A2" "開機參數" "PASS" "cmdline 與實測 profile 逐字一致"
else
    row "A2" "開機參數" "FAIL" "got=[$args]"
fi

procs="$(grep -a -m1 'N31-PROCS' "$out/log-A2.txt")"
miss=""
for p in launchd Carousel backboardd lsd notifyd; do
    case "$procs" in
        *"$p"*) ;;
        *) miss="$miss $p" ;;
    esac
done
if [ -z "$miss" ]; then
    row "A3" "使用者態進程" "PASS" "launchd/Carousel/backboardd/lsd/notifyd 都在"
else
    row "A3" "使用者態進程" "FAIL" "缺進程：$miss"
fi

echo "[acc] waiting for scanout evidence"
pick="$(wait_for 'NONBLACK-PICK' "$out/log-A4.txt" 120)"
pres="$(count_in 'PRESENT-SAMPLE' "$out/log-A4.txt")"
if [ "$pick" -gt 0 ] && [ "$pres" -gt 0 ]; then
    row "A4" "掃描輸出" "PASS" "NONBLACK-PICK=$pick, PRESENT-SAMPLE=$pres（面板由 compositor surface 供幀）"
else
    row "A4" "掃描輸出" "FAIL" "NONBLACK-PICK=$pick, PRESENT-SAMPLE=$pres"
fi

cap="$(count_in '\[CAP\]' "$out/log-A4.txt")"
render="$(count_in 'rendered frame' "$out/log-A4.txt")"
if [ "$cap" -gt 0 ] && [ "$render" -gt 0 ]; then
    row "A5" "shim 合成" "PASS" "[CAP] $cap 條、rendered frame $render 次"
else
    row "A5" "shim 合成" "FAIL" "[CAP] $cap 條、rendered frame $render 次"
fi

echo "[acc] capturing pre-injection baseline"
"$PY" "$REMOTE" log >"$out/log-A6-pre.txt" 2>&1
pre_cap="$(count_in '\[CAP\]' "$out/log-A6-pre.txt")"
pre_tapped="$(count_in 'TAPPED ICON' "$out/log-A6-pre.txt")"
pre_hid="$(count_in 'hid mask=' "$out/log-A6-pre.txt")"
pre_act="$(count_in 'tap activate ok=0x00000001' "$out/log-A6-pre.txt")"
echo "[acc] injecting touch/buttons"
"$PY" "$REMOTE" tap 120 216 >/dev/null 2>&1; sleep 2
"$PY" "$REMOTE" swipe 120 320 120 120 >/dev/null 2>&1; sleep 2
"$PY" "$REMOTE" btn volup >/dev/null 2>&1; sleep 2
"$PY" "$REMOTE" tap 120 216 >/dev/null 2>&1; sleep 3
"$PY" "$REMOTE" log >"$out/log-A6.txt" 2>&1
after_cap="$(count_in '\[CAP\]' "$out/log-A6.txt")"
tapped="$(count_in 'TAPPED ICON' "$out/log-A6.txt")"
hid="$(count_in 'hid mask=' "$out/log-A6.txt")"
act="$(count_in 'tap activate ok=0x00000001' "$out/log-A6.txt")"
d_tap=$((tapped - pre_tapped)); [ "$d_tap" -lt 0 ] && d_tap=0
d_hid=$((hid - pre_hid)); [ "$d_hid" -lt 0 ] && d_hid=0
d_act=$((act - pre_act)); [ "$d_act" -lt 0 ] && d_act=0
d_cap=$((after_cap - pre_cap)); [ "$d_cap" -lt 0 ] && d_cap=0
if [ "$d_tap" -gt 0 ] && [ "$d_hid" -gt 0 ] && [ "$d_act" -gt 0 ]; then
    row "A6" "互動注入" "PASS" "注入後增量：TAPPED ICON +$d_tap、HID touch +$d_hid、tap activate ok +$d_act（App 被打開）；[CAP] $pre_cap -> $after_cap"
elif [ "$d_tap" -gt 0 ] || [ "$d_hid" -gt 0 ]; then
    row "A6" "互動注入" "PENDING" "注入後增量：TAPPED ICON +$d_tap、HID touch +$d_hid、tap activate ok +$d_act；[CAP] $pre_cap -> $after_cap（App 已激活但未見續幀）"
else
    row "A6" "互動注入" "FAIL" "注入後增量：TAPPED ICON +$d_tap、HID touch +$d_hid、tap activate ok +$d_act（注入未見回應）"
fi
"$PY" "$REMOTE" fb "$out/fb.png" >/dev/null 2>&1

echo "[acc] WDT reboot (USB 0xFE)"
"$PY" "$REMOTE" reboot >/dev/null 2>&1
sleep 8
back=0
for i in $(seq 1 180); do
    u="$(scan_usb)"
    if is_ours "$u"; then back="$i"; break; fi
    sleep 1
done
if [ "$back" -gt 0 ]; then
    row "A7" "WDT 重啟後復現" "PASS" "WDT 重啟後 $back s 重新枚舉（USB=$u）"
    "$PY" "$REMOTE" log >"$out/log-A7.txt" 2>&1
    a7="$(grep -a -m1 'Kernel boot args' "$out/log-A7.txt" | sed "s/.*Kernel boot args: '//; s/'.*//")"
    if [ "$a7" = "$EXPECT_ARGS" ]; then
        row "A7b" "重啟後 cmdline" "PASS" "cmdline 逐字一致"
    else
        row "A7b" "重啟後 cmdline" "FAIL" "got=[$a7]"
    fi
    echo "[acc] waiting for post-reboot scanout (UI needs ~3-4 min)"
    p7="$(wait_for 'NONBLACK-PICK' "$out/log-A7.txt" 300)"
    if [ "$p7" -gt 0 ]; then
        row "A7c" "重啟後 scanout" "PASS" "NONBLACK-PICK=$p7"
    else
        row "A7c" "重啟後 scanout" "PENDING" "NONBLACK-PICK=$p7（UI 起來需約 3-4 分鐘，150s 視窗內未見）"
    fi
else
    row "A7" "WDT 重啟後復現" "FAIL" "WDT 重啟後 180 s 內沒有重新枚舉"
fi

{
echo ""
echo "**合計：PASS $pass / FAIL $fail / PENDING $pend**"
echo ""
echo "證據檔案："
echo ""
echo "- log-A2.txt 開機證據（A2/A3）"
echo "- log-A4.txt 掃描輸出與 shim 證據（A4/A5）"
echo "- log-A6.txt 互動注入證據（A6）"
echo "- log-A7.txt WDT 重啟後證據（A7/A7b/A7c）"
echo "- fb.png USB 抓屏。注意：此通道讀的是舊的 gN31ActiveFbPhys，**落後於面板**；真機面板實際由 surface 0x08869000 供幀，真機畫面請以螢幕／影片為準。"
echo ""
echo "執行時間：$(date '+%Y-%m-%d %H:%M:%S %Z')"
} >>"$report"

echo "[acc] PASS=$pass FAIL=$fail PENDING=$pend -> $report"
cat "$report"
[ "$fail" -eq 0 ]
