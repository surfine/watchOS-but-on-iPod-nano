#!/bin/bash
# tests/run.sh — health_export.py 的單元測試（工單 WO-M8）。
# 測試資料全部是手寫或腳本產生的合成檔，不會讀使用者的健康資料。
set -euo pipefail
cd "$(dirname "$0")"
exec python3 -m unittest -v
