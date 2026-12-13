#!/bin/bash
# 24-acceptance.sh <tag> : one-pass acceptance report for a finished NGLR run (run/logs/<tag>.serial.log
# and the run's .out in $S).  Prints one PASS/FAIL/INFO line per check, so a single boot answers every
# question at once instead of one question per run.
tag=$1; S=${S:-$PWD}
here=$(cd "$(dirname "$0")" && pwd); L="$here/../../../run/logs/$tag.serial.log"; O="$S/$tag.out"
[ -f "$L" ] || { echo "$tag: no serial log"; exit 1; }
c(){ grep -a -c -E "$1" "$L"; }
v(){ printf '%-5s %-34s %s\n' "$1" "$2" "$3"; }
ok(){ [ "$1" = 1 ] && echo PASS || echo FAIL; }
p=$(c 'panic\('); v "$(ok $((p==0)))" "no kernel panic" "panic=$p"
cr=$(c 'user crash.*(Carousel|backboardd|mediaserverd)'); v "$(ok $((cr==0)))" "no Carousel/backboardd/mediaserverd crash" "crashes=$cr"
nk=$(c 'no killable process'); v "$(ok $((nk==0)))" "jetsam never stuck (no killable)" "count=$nk"
kills=$(grep -a -E 'N31-JS\] SIGKILL' "$L" | sed -E 's/.*pid=[0-9]+ ([^ ]+) .*stage=([0-9]).*/\1@\2/' | sort | uniq -c | tr '\n' ' ')
v INFO "jetsam kills (name@stage)" "${kills:-none}"
ks=$(grep -a -m1 'AppleKeyStore: lock state' "$L" | sed -E 's/.*-> ([0-9]+).*/\1/'); v "$(ok $([ "$ks" = 3 ] && echo 1 || echo 0))" "AKS lock state = 3 (no passcode)" "first=${ks:-none}"
lr=$(grep -a 'AppleKeyStore: lock request' "$L" | tail -1 | sed -E 's/.*total=([0-9]+).*/\1/'); old=$(c 'unhandled selector=32')
v "$(ok $(( ${lr:-0} < 64 && old == 0 )))" "no lock loop (sel 32 total < 64)" "lock requests=${lr:-0} old-unhandled=$old"
np=$(c 'AppleKeyStore: notification port registered'); v "$(ok $((np>0)))" "keybagd notification port" "registrations=$np"
spj=$(grep -a -E 'N31-SPJ\] powerd' "$L" | tail -1 | sed -E 's/.*band=([0-9-]+).*/\1/'); v "$(ok $([ "$spj" = 14 ] && echo 1 || echo 0))" "jetsamproperties loaded (powerd band 14)" "powerd band=${spj:-?}"
car=$(grep -a -E 'N31-SPJ\] Carousel' "$L" | tail -1 | cut -c1-110); v INFO "Carousel spawn attrs" "${car:-none}"
w=$(grep -a 'N31-HB t=' "$L" | tail -1 | sed -E 's/.*t=([0-9]+)s\].*wire=([0-9]+).*/\2@\1s/'); wn=${w%@*}
v "$(ok $(( ${wn:-99999} < 6600 )))" "wired stays < 6600 pages" "last=${w:-?}"
vd=$(grep -a 'vsync tick dropped' "$L" | tail -1 | sed -E 's/.*total=//'); v INFO "vsync ticks dropped" "${vd:-0}"
dec=$(grep -a 'frames decoded' "$L" | tail -1 | sed -E 's/.*decoded //' | tr -dc 0-9); rate=$(c 'rate\*100 100')
v "$(ok $(( ${dec:-0} > 0 && rate > 0 )))" "H.264 decoding and playing" "frames=${dec:-0} play=$rate"
sf=$(grep -a -m1 'selface:' "$L" | cut -c1-200); v INFO "face selection" "${sf:-none}"
if [ -f "$O" ]; then
  big=$(grep -E 'shot ' "$O" | awk '{for(i=1;i<=NF;i++) if($i ~ /^colours=/){split($i,a,"="); if(a[2]>5000) n++}} END{print n+0}')
  v "$(ok $((big>0)))" "screen shows video (shots >5000 colours)" "shots=$big"
  last=$(grep -E 'shot ' "$O" | tail -6 | awk '{print $3}' | sort -u | wc -l | tr -d ' ')
  v "$(ok $((last>1)))" "screen still changing at the end" "distinct of last 6 shots=$last"
fi
sc=$(grep -a -m1 'selface: NTKClockViewController _selectFaceFromLibrary' "$L" | wc -l | tr -d ' '); v INFO "selface switched the clock view" "called=$sc"
X="${S}/exp-$tag"
if [ -d "$X" ]; then
  jl=$(grep -a -h -m1 'JetsamProperties loaded' -r "$X" 2>/dev/null | cut -c1-140); v INFO "launchd jetsam log" "${jl:-not found}"
  cr=$(find "$X" -name '*.ips' -o -name '*.crash' -o -name '*.plcrash' 2>/dev/null | wc -l | tr -d ' '); v INFO "crash reports exported" "$cr in $X"
fi
# --- 0041/0042/0045 additions ---
asr=$(grep -a 'AppleKeyStore: assertion' "$L" | tail -1 | cut -c1-100); v INFO "AKS lock assertions" "${asr:-none}"
fl=$(grep -a -m1 'N31-JS\] fatal limits' "$L" | cut -c1-90); v INFO "jetsam fatal-limit mode" "${fl:-none}"
ol=$(grep -a -c 'N31-JS\] over limit' "$L"); v INFO "over-limit reports (footprint)" "$ol $(grep -a 'N31-JS\] over limit' "$L" | sed -E 's/.*pid=[0-9]+ ([^ ]+) .*footprint=([0-9]+K) limit=([0-9]+MB).*/\1:\2\/\3/' | sort -u | head -6 | tr '\n' ' ')"
m78=$(grep -a -c -E 'N31-MSC\].* cmd=(5|6|7|8) ' "$L"); v INFO "memorystatus_control cmd 5-8 calls" "$m78"
C="$here/../../../run/crawl/$tag/crawl.jsonl"
if [ -f "$C" ]; then
  for a in Timer Alarm Music Activity Settings; do
    n=$(grep -c "\"app\": \"[^\"]*$a" "$C"); x=$(grep -c "\"kind\": \"crash\".*$a\|$a.*\"kind\": \"crash\"" "$C"); v INFO "crawl $a" "steps=$n crashes=$x"
  done
fi
Q="$here/../../../run/logs/$tag.qemu.log"
if [ -f "$Q" ] && grep -a -q 'nano7-bt' "$Q"; then
  v INFO "BT HCI lines" "$(grep -a -c 'nano7-bt' "$Q") conn=$(grep -a -c -i 'Create_Connection' "$Q") ioreq=$(grep -a -c -i 'IO_Capability_Req' "$Q") pin=$(grep -a -c -i 'PIN_Code_Request' "$Q") sdp=$(grep -a -c -i 'SDP' "$Q")"
fi
