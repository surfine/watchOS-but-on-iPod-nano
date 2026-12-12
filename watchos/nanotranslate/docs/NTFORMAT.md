# `.nt` 載入格式（第 1 版）

`.nt` 檔是一個翻譯單元，給核心在映射 shared region 時載入（WO-M1）。`tools/ntc.py` 每次輸出 `OUT.json` 時一併寫 `OUT.nt`。Python 讀寫在 `nt/ntformat.py`，`tests/test_ntformat.py` 檢查讀回的內容與 manifest 逐位元組相同。

一個 `.nt` 檔含五樣東西：

1. `__NT_TEXT`：翻譯後的 ARMv6 碼與執行期 helper，連結在固定位址 `nt_base`（目前 `0x3f000000`）。
2. 補丁表：要寫到 cache `__TEXT` 上的位元組，包括函式入口 stub、例外落點 stub 與 trap。
3. slide 重定位表：`__NT_TEXT` 裡哪些 32 位元字要加 slide，附每頁索引。
4. 反向表：`__NT_TEXT` 位址對回原指令位址。
5. trap 表：原位址對到 `__NT_TEXT` 位址。

## 通則

- 全部是小端序。表的位移都從檔案開頭算起。
- 原映像的位址一律存**未加 slide** 的值（cache 檔裡的 VM 位址）。裝置上的位址 = 存的值 + slide。
- `__NT_TEXT` 的位址不加 slide。它固定在 `nt_base`，翻譯碼內部的絕對參照（函式之間、helper、常數池）都已經是最終值。

## 標頭（0x50 bytes，位移 0）

| 位移 | 型別 | 欄位 | 說明 |
|---|---|---|---|
| 0x00 | char[4] | `magic` | `"NTX1"` |
| 0x04 | u16 | `version` | 1 |
| 0x06 | u16 | `header_size` | 0x50 |
| 0x08 | u32 | `nt_base` | `__NT_TEXT` 的映射位址 |
| 0x0C | u32 | `text_off` | `__NT_TEXT` 在檔內的位移，4096 對齊 |
| 0x10 | u32 | `text_size` | `__NT_TEXT` 的位元組數，等於 manifest 的 `size` |
| 0x14 | u32 | `patch_off` | 補丁表位移 |
| 0x18 | u32 | `patch_count` | 補丁筆數 |
| 0x1C | u32 | `reloc_off` | 重定位表位移 |
| 0x20 | u32 | `reloc_count` | 重定位筆數 |
| 0x24 | u32 | `page_index_off` | 每頁索引位移 |
| 0x28 | u32 | `text_pages` | `__NT_TEXT` 的 4 KiB 頁數（向上取整） |
| 0x2C | u32 | `reverse_off` | 反向表位移 |
| 0x30 | u32 | `reverse_count` | 反向表筆數 |
| 0x34 | u32 | `trap_off` | trap 表位移 |
| 0x38 | u32 | `trap_count` | trap 筆數 |
| 0x3C | u32 | `flags` | 0，保留 |
| 0x40 | u8[16] | `cache_uuid` | 來源 dyld cache 標頭 0x58 的 UUID；獨立 Mach-O 為全 0 |

核心載入前要比對 `cache_uuid` 與正在映射的 cache。不同就不載入，因為補丁位址與內容只對那一份 cache 有效。

## 補丁表

每筆長度可變，從 `patch_off` 起連續存放，依 `addr` 遞增：

| 位移 | 型別 | 欄位 |
|---|---|---|
| 0 | u32 | `addr`：原位址（未加 slide） |
| 4 | u16 | `len`：位元組數 |
| 6 | u8 | `kind`：0 函式入口 stub、1 例外落點 stub、2 trap |
| 7 | u8 | 0 |
| 8 | u8[len] | 要寫入的位元組，之後補 0 到 4 對齊 |

套用方式：把 `len` 個位元組寫到 `addr + slide`。補丁之間不重疊，而且都落在 cache 的 `__TEXT`。這些頁被寫過一次以後，所有行程共用同一份（copy-on-write 一次）。

stub 的形式（`docs/DESIGN.md` §2）：

- Thumb 起點、4 對齊：`bx pc; nop; ldr pc,[pc,#-4]; .word T`，12 bytes。
- Thumb 起點、2 對齊：`nop; bx pc; ldr pc,[pc,#-4]; .word T`，14 bytes。
- ARM 起點：`ldr pc,[pc,#-4]; .word T`，8 bytes。

`T` 是 `__NT_TEXT` 的位址，不加 slide，所以 stub 位元組與 slide 無關。

trap 的形式：Thumb `udf #0x4e`（`4e de`，2 bytes），ARM `udf #0x4e4e`（`fe e4 f4 e7`，4 bytes）。trap 只用在例外落點離下一個落點或函式結尾太近、放不下 stub 的地方。

## slide 重定位表與每頁索引

- 重定位表有 `reloc_count` 個 u32，依遞增排序。每個值是 `__NT_TEXT` 內的位移，該處的 32 位元字存的是原映像位址。套用方式是該字加上 slide。
- 每頁索引有 `text_pages + 1` 個 u32。第 i 個值是第一筆位移 ≥ `i × 4096` 的重定位編號。所以第 i 頁的重定位是編號 `[index[i], index[i+1])` 的那幾筆。

被重定位的字一定 4 對齊（常數池），不會跨頁。

核心有兩種做法，結果相同（`tests/test_ntformat.py` 比對過）：

- 開機時把 `__NT_TEXT` 讀進記憶體，一次套完全部重定位。
- 缺頁時從檔案讀一頁，只套這一頁的重定位。這樣頁仍可丟棄、重讀，也能和 WO-M2 的逐頁 LZ4 解壓放在同一處。

slide 為 0 時可以跳過重定位，直接映射檔案頁。

## 反向表

`reverse_count` 筆，每筆 8 bytes，依 `nt_off` 遞增：

| 位移 | 型別 | 欄位 |
|---|---|---|
| 0 | u32 | `nt_off`：`__NT_TEXT` 內的位移 |
| 4 | u32 | `orig`：見下 |

查法：PC 在 `nt_base + nt_off` 以上、下一筆以下時，屬於這一筆。

- `orig` 是偶數且不為 0：PC 在原指令 `orig` 的翻譯碼裡，原指令的 CFI 適用。回報給 unwinder、`dladdr` 的位址是 `orig + slide`。
- `orig` 是奇數：PC 在替換函式裡，被替換的原函式起點是 `orig & ~1`。原 CFI 不適用。
- `orig` 為 0：執行期 helper（例如 `__nt_udiv`），沒有對應的原指令。

同一個 `nt_off` 有好幾個原指令標籤時，取最後一個。這是因為前面幾個（例如 IT、`dmb`）沒有產生程式碼，真正從那個位址開始的是最後一個。

## trap 表

`trap_count` 筆，每筆 8 bytes，依 `orig` 遞增：`u32 orig`（未加 slide）、`u32 target`（`__NT_TEXT` 位址）。

核心收到未定義指令例外、而且 PC − slide 在 trap 表裡時，把 PC 設成 `target`，CPSR.T 清 0（翻譯碼都是 ARM 模式），其他暫存器不動，然後回到使用者模式。不在表裡的 `udf` 照一般 SIGILL 處理。

## 檔案佈局

```
0x0000  標頭（0x50）
        補丁表
        重定位表
        每頁索引
        反向表
        trap 表
        補 0 到 4096 對齊
text_off  __NT_TEXT（text_size bytes）
```

反向表只在拋例外、回溯、`dladdr` 時才讀。它比 `__NT_TEXT` 大（libc 閉包約 1.6 倍，E-11），所以核心不該把它常駐在記憶體，而是留在檔案裡依需讀取。

## 還沒定的部分

- 多個 `.nt` 檔怎麼合併成一個裝置映像（目前每個翻譯單元各自連結在 `0x3f000000`，彼此會重疊）。
- 反向表的壓縮（例如每函式一筆起點，加上逐指令的差值）。
- 例外處理端：unwinder 與 personality 要先經反向表把翻譯碼 PC 換回原位址，再查 LSDA。這部分還沒實作。
