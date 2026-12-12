# ADR 0002：壓縮編碼策略

- 狀態：暫定（堆積頁語料到位後定案）
- 日期：2026-12-12
- 證據：`results/compress/arm1176-emu-w222.txt`、`hybrid-w222.txt`、`host-w222.txt`、`n31fuzz-300k.txt`

## 量到的事實（ARM1176，QEMU `-icount shift=0`，模擬器指令數，非真機週期）

| 語料（2.2.2） | 策略 | 每千頁省下頁數 | 壓縮 k 指令/頁 | 解壓 k 指令/頁 |
|---|---|---|---|---|
| cache_data（可寫映射） | LZ4 | 476 | 50.2 | 13.3 |
| | WKdm | 506 | 25.0 | 17.2 |
| | WKdm→LZ4（xnu-3789 式） | 518 | 51.8 | 16.9 |
| files | LZ4 | 460 | 35.6 | 15.2 |
| | WKdm | 146 | 20.7 | 14.5 |
| frames（BGRA） | LZ4 | 917 | 16.1 | 10.2 |
| | 同值頁＋LZ4 | 922 | 6.4 | 3.4 |
| cache_text | LZ4 | 256 | 67.9 | 14.7 |
| | WKdm | 59 | 22.4 | 16.2 |

LZO1X-1 在 cache_data 上壓縮 69.8k、解壓 25.3k 指令/頁，比 LZ4 慢，而且是 GPL。

## 決定

1. 每個 slot 記錄自己的 codec（`nvm_slot.codec`），所以策略可以在執行期改，不必重新壓已存的頁。
2. 同值頁檢查（全部 32 位元字相同，含全零與黑色 ARGB `0xff000000`）一律先做，命中就 0 bytes 存放。
3. 預設 codec：LZ4（BSD-2，上游 commit cb916d70）。原因：在位元組資料（files、frames、text）上 WKdm 幾乎沒用，而在 cache_data 上 WKdm 只多省 6%。
4. WKdm 保留成選項，等堆積頁語料。若匿名堆積頁上 WKdm 比 LZ4 多省 ≥ 5%，就在「匿名頁」這類改用 WKdm 先試、失敗再 LZ4。
5. 存入上限：壓縮後 > 3072 B 的頁不存，標成「難壓」並留在 LRU 上（見 ADR 0005 的難壓標記）。

## 放棄

- LZO1X-1：比 LZ4 慢約 40%，比例沒有更好，授權是 GPL。
- 只用 WKdm：files 與 text 上比例很差。
- n31 自帶的 LZ4 移植可以沿用（fuzz 300k 次 0 錯），但上游 LZ4 與它輸出相容，選上游以便日後更新。

## 證偽

在 NanoEmu 取得匿名堆積頁語料後，重跑 `tools/hybrid.py`。若 WKdm 在匿名頁上比 LZ4 多省 < 5%，第 4 點不啟用。
