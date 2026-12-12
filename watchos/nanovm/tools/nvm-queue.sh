#!/usr/bin/env bash
# Run NanoVM boots one at a time: wait for the previous one of ours, and for fewer than 4 qemu (NB-D07).
#   bash tools/nvm-queue.sh "<tag>|<bundle>|<os 2.2.2|2.1>" ...
set -u
n7="${N7_ROOT:?set N7_ROOT to the folder that holds this checkout as src/, next to run/ and build/}"
out="${NVM_OUT:-$(cd "$(dirname "$0")/.." && pwd)/results/memprof}"
TL222="240:shot,290:shot,300:BTN 0x40 1,300:BTN 0x40 0,400:shot,420:TCH 155 155 1,422:TCH 155 155 0,450:shot,500:shot,560:shot,600:shot"
TL21="120:shot,200:shot,260:TCH 100 252 1,262:TCH 100 252 0,300:shot,360:shot,420:shot"
for spec in "$@"; do
    IFS='|' read -r tag bundle os <<< "$spec"
    while pgrep -f "18-nglr-run.sh nvm|nvm-drive.py" >/dev/null || [ "$(pgrep -f qemu-system-arm | wc -l)" -ge 4 ]; do sleep 20; done
    echo "$(date +%H:%M:%S) start $tag"
    cd "$n7"
    if [ "$os" = "2.1" ]; then
        NVM_TIMELINE="$TL21" python3 "$out/../../tools/nvm-drive.py" --tag "$tag" --image "dist/watchos-2.1/watchOS 2.1.img" --bundle "$bundle" --seconds 450 > "$out/$tag.driver.txt" 2>&1
        rm -f "run/images/$tag.hfs"
    else
        NGLR_DRIVER=../nanovm/tools/nvm-drive.py NGLR_BUNDLE="$bundle" NVM_TIMELINE="$TL222" \
            bash src/watchos/rebuild/18-nglr-run.sh "$tag" "nglr img2x hexpack" 630 > "$out/$tag.driver.txt" 2>&1
    fi
    gzip -c "run/logs/$tag.serial.log" > "$out/logs/$tag.serial.log.gz"; cp run/logs/$tag.*.png "$out/logs/" 2>/dev/null
    echo "$(date +%H:%M:%S) done $tag images:$(ls run/images | tr '\n' ' ')"
done
