#!/bin/bash
# tests/run.sh — prep_music.py 的端對端測試。
# 全部測試曲與封面都是用 ffmpeg sine / color 自己合成的，不會碰使用者的音樂。
set -euo pipefail

# 測試會 import 工具本身；不要在專案目錄裡留下 __pycache__
export PYTHONDONTWRITEBYTECODE=1

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(dirname "$HERE")"
TOOL="$ROOT/prep_music.py"
WORK="$(mktemp -d /tmp/prep_music_test.XXXXXX)"

cleanup() {
    rm -rf "$WORK"
}
trap cleanup EXIT

echo "work dir : $WORK"
echo "tool     : $TOOL"
echo

echo "===== 0. 環境 ====="
python3 --version
/opt/homebrew/bin/ffmpeg -version | head -1
/opt/homebrew/bin/ffprobe -version | head -1
echo

echo "===== 1. 產生測試曲與封面（不使用使用者音樂） ====="
python3 "$HERE/fixtures.py" "$WORK/src"
echo

echo "===== 2. 第一次執行（--fixed-time） ====="
python3 "$TOOL" --in "$WORK/src" --out "$WORK/out" --fixed-time
cp "$WORK/out/manifest.json" "$WORK/manifest_run1.json"
echo

echo "===== 3. 重跑同一個輸出目錄（驗證冪等與逐位元相同） ====="
python3 "$TOOL" --in "$WORK/src" --out "$WORK/out" --fixed-time
echo

echo "===== 4. 跑到另一個輸出目錄 ====="
python3 "$TOOL" --in "$WORK/src" --out "$WORK/out2" --fixed-time
echo

echo "===== 5. --aac-kbps 128 ====="
python3 "$TOOL" --in "$WORK/src" --out "$WORK/out3" --aac-kbps 128 --fixed-time
echo

echo "===== 6. 斷言檢查 ====="
python3 "$HERE/check.py" "$WORK"
echo
echo "===== 7. 單元測試 ====="
python3 -m unittest discover -s "$HERE" -p "test_*.py" -v
