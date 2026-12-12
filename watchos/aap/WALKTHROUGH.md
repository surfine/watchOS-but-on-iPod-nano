# Walkthrough（驗收紀錄）

這份由 Claude 側邊 session 補寫。agy 在寫完程式與測試後就用完額度，沒有產出 Walkthrough，也沒有更新 TASKS.md。

## 修正
- `tests/run.sh`：`-I$LIB_DIR` 原本放在未加引號的 `$CFLAGS` 裡，路徑含空格時編譯失敗。改成在編譯命令中以 `"-I$LIB_DIR"` 單獨傳入。其他檔案沒有改。

## 測試（2026-12-12，Apple clang，`-std=c99 -Wall -Wextra -Werror -pedantic -O2`）
```
test_aes128: PASS=11 FAIL=0
test_aap: PASS=125 FAIL=0
test_aap_ble: PASS=34 FAIL=0
TOTAL: PASS=170 FAIL=0
RESULT: ALL PASS
```

## 變異測試（在副本上改，原檔未動）
| 改動 | 結果 |
|---|---|
| `aap_encode_subscribe` 的遮罩 0xFFFFFFFF → 0xFFFFFFFE | 1 項 FAIL |
| `subscribe_mask` 的 buf[9] 改取 `mask >> 16` | 2 項 FAIL |
| AES S-box 第一個值 0x63 → 0x62 | 7 項 FAIL（2 個 suite） |

## 未驗證
- 沒有交叉編譯成 armv7k。
- 沒有接上真的 L2CAP 或 BLE 傳輸，也沒有在模擬器或真機上跑。
- TASKS.md 的勾選狀態停在 agy 中斷時，沒有更新。

## 主 session 驗收（2026-12-12）
- 重跑 `tests/run.sh`：170 項全過。
- armv7k：`clang -target armv7k-apple-ios9.0 -O2 -std=c99 -Wall -Wextra -Werror -pedantic -Wno-incompatible-sysroot -c` 三個檔案都沒有警告。目的檔 `__TEXT` 共約 8.7 KB，外部依賴只有 `memset` 與 stack protector。
- 外洩關鍵字掃描乾淨，沒有 Apple 資料。`tests/fixtures/real_adverts.inc` 是 n7airpods 的 MIT 測試向量，有註明出處。
- 另做 3 種變異：拿掉多餘尾端位元組的檢查（1 項失敗），電池狀態讀錯位元組（2 項失敗），電量上限 100 改成 101（原本 0 項失敗，測試沒有涵蓋）。補了邊界測試「100 是電量、101 是 -1 並保留原值」，之後 `> 101` 和 `>= 100` 兩種改法都會失敗。現在共 171 項全過。
- 仍未驗證：還沒接上真的 L2CAP 傳輸（要等 A2DP 配對打通），沒有在模擬器或真機上跑。
