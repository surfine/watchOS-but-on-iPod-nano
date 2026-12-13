#!/bin/bash
# 跑 sync_calendar.py 的單元測試（工單 WO-M3）。
set -euo pipefail
cd "$(dirname "$0")"
exec python3 -m unittest -v
