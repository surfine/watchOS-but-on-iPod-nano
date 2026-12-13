#!/bin/bash
# tests/run.sh — prep_photos.py 的端對端測試。
# 全部測試圖都是自己產生的，不會碰使用者的照片。
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(dirname "$HERE")"
TOOL="$ROOT/prep_photos.py"
WORK="$(mktemp -d /tmp/prep_photos_test.XXXXXX)"

cleanup() {
    rm -rf "$WORK"
}
trap cleanup EXIT

echo "work dir : $WORK"
echo "tool     : $TOOL"
echo

echo "===== 0. 環境 ====="
python3 --version
/usr/bin/sips --version
echo

echo "===== 1. 產生測試圖（不使用使用者照片） ====="
python3 "$HERE/fixtures.py" "$WORK/src"
echo

echo "===== 2. 預設參數轉換（--long-edge 480 --quality 80 --max-bytes 153600） ====="
python3 "$TOOL" --in "$WORK/src" --out "$WORK/out"
echo

echo "===== 3. 重跑一次（驗證檔名冪等） ====="
python3 "$TOOL" --in "$WORK/src" --out "$WORK/out2"
echo

echo "===== 4. 縮小 --max-bytes 50000（觸發品質逐步下降） ====="
python3 "$TOOL" --in "$WORK/src" --out "$WORK/out3" --max-bytes 50000
echo

echo "===== 5. --max-bytes 10000（品質降到 40 仍過大，應略過並記錄原因） ====="
python3 "$TOOL" --in "$WORK/noise_only" --out "$WORK/out4" --max-bytes 10000
echo

echo "===== 6. 斷言檢查 ====="
python3 "$HERE/check.py" "$WORK"
echo
echo "===== 7. 單元測試 ====="
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s "$HERE" -p "test_*.py" -v
