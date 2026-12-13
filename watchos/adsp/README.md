# ADSP DSP 程式載入計畫（`adsp_fw`）

獨立 C99 函式庫：解析韌體裡的 DSP 表、算出 18 筆區段映射值、產出「要把哪些位元組寫到哪裡」的載入計畫。
之後核心驅動直接用它。

**函式庫本身不含任何 Apple 資料**：執行時由呼叫端提供使用者自己的韌體影像緩衝。
零 malloc、無全域可變狀態、所有讀取都先檢查 `fw_len` 邊界。

## 檔案

| 檔案 | 內容 |
|---|---|
| `adsp_fw.h` | 公開 API、回傳碼、資料結構 |
| `adsp_fw.c` | 實作 |
| `tests/run.sh` | 建置、單元測試、AddressSanitizer、選用的真韌體核對、變異測試 |
| `tests/test_pack.c` | 打包公式與 18 筆映射 |
| `tests/test_parse.c` | 合成假韌體的解析與邊界檢查 |
| `tests/test_plan.c` | 載入計畫 |
| `tests/test_firmware.c` | 真韌體核對（選用，只比對數字） |

## 規格依據

唯一依據是 本專案的硬體筆記（不在公開 repo） 的「DSP 韌體與共用初始化」一節，
以及同目錄的 `adsp-retail.py`（已能解析表，本函式庫把同一套邏輯改寫成 C）。
規格沒寫的地方一律回報錯誤，不猜測，見〈未解問題〉。

## 資料格式

- 檔案位移 = `VA - 0x07fffc00`。
- 表：前兩個 word 是 entry 數與 entry 表 VA。type 2 的表在 `0x08678448`，type 0 的表在 `0x08689c74`。
- entry：12 bytes。`+0` 的低位元組是地址空間 type、第二個位元組是 stage，`+4` 是宣告的 word 數，`+8` 指向首節點。
- 節點：`+0` 是地址運算的起始值，`+4` 指向下個節點，`+8` 是 word 數，`+0xc` 開始是來源資料。
- 節點的 `next` 為 0 代表串列結束；首節點為 0 視為空串列（回 `ADSP_ERR_FORMAT`，與 `adsp-retail.py` 一致）。

## API

```c
int adsp_table_parse(const uint8_t *fw, size_t fw_len, uint32_t table_va, adsp_table *out);
uint32_t adsp_region_pack(int pool, uint32_t iram_offset, uint32_t dsp_first, uint32_t dsp_last);
int adsp_region_map(int codec_type, uint32_t out[18]);
int adsp_load_plan(const adsp_table *t, int stage, adsp_chunk *chunks, size_t cap, size_t *n);
```

### 回傳碼

| 值 | 名稱 | 意義 |
|---:|---|---|
| 0 | `ADSP_OK` | 成功 |
| -1 | `ADSP_ERR_ARG` | 參數為 NULL 或無效 |
| -2 | `ADSP_ERR_RANGE` | 位址或長度超出影像範圍（含 word 數過大） |
| -3 | `ADSP_ERR_CYCLE` | 節點串列的 next 指標成環 |
| -4 | `ADSP_ERR_FORMAT` | entry 數超過上限、空串列、累計長度溢位 |
| -5 | `ADSP_ERR_CAPACITY` | 呼叫端提供的 chunk 緩衝不足 |
| -6 | `ADSP_ERR_UNSUPPORTED` | 規格未給細節，無法實作（loader 的 type 0 stage 0/1 分支） |
| -7 | `ADSP_ERR_DEST_UNKNOWN` | 來源側完整，但目的地寫入位址規格未給 |

### `adsp_table_parse`

成功才寫回 `out`，失敗時 `out` 保持不變。每個 entry 會算出片段數、來源位元組數與來源包絡
（`[最小起點, 最大終點)`，涵蓋節點間空隙）。走訪前先用 Floyd 龜兔法檢查 next 是否成環，
不需要額外記憶體也不會無窮迴圈。影像必須小於 4 GiB（位移以 `uint32` 表示）。

`adsp_table` 會借用 `fw` 指標（不複製），所以 `adsp_table` 存活期間該緩衝必須保持有效且不變；
`adsp_load_plan` 會從它重新走一次節點串列。

### `adsp_region_pack` / `adsp_region_map`

打包公式（規格原文）：

```text
stride = (pool == 1 ? 2 : 4)
address_page = (iram_offset - stride * dsp_first) >> 8
packed = (1 << 31) | (pool << 30) | ((address_page & 0x7ff) << 18)
packed |= (((dsp_last >> 7) & 0x1ff) << 9) | ((dsp_first >> 7) & 0x1ff)
```

`adsp_region_map` 依規格的 slot 表填 18 筆，`codec_type` 只接受 0 與 2。
每一列的期望值（由公式算出，測試逐列核對）：

| slot | codec | pool | DSP 起訖 | IRAM 偏移 | 期望值 |
|---:|---|---:|---|---:|---|
| 2 | 0／2 | 0 | `0x0000–0x07ff` | `0x10000` | `0x84001e00` |
| 3 | 0／2 | 0 | `0x0800–0x0fff` | `0x12000` | `0x84003e10` |
| 4 | 0／2 | 0 | `0x1000–0x17ff` | `0x14000` | `0x84005e20` |
| 5 | 0／2 | 0 | `0x1800–0x1fff` | `0x16000` | `0x84007e30` |
| 10 | 2 | 1 | `0x0000–0x172d` | `0x18000` | `0xc6005c00` |
| 11 | 2 | 0 | `0x1780–0x187f` | `0x1af00` | `0x8544602f` |
| 10 | 0 | 1 | `0x0000–0x2e6f` | `0x18000` | `0xc600b800` |
| 11 | 0 | 0 | `0x2e80–0x2eff` | `0x1dd00` | `0x848cba5d` |
| 12 | 0／2 | 1 | `0xfd80–0xfdff` | `0x1ff00` | `0xc013f7fb` |

未在 slot 表列出的 slot 填 0。

### `adsp_load_plan`

依 entry 表順序、串列節點順序輸出 chunk。每個 chunk 帶：

| 欄位 | 意義 |
|---|---|
| `src_off` / `src_len` | 來源檔案位移與長度（`count_words * 4`） |
| `node_va` | 節點 VA |
| `start_value` | 節點 `+0` 的原始值，未做任何換算 |
| `dest_type` | 目的地地址空間 type（= entry 的 type） |
| `dest_addr` | 目的地寫入位址；`flags` 含 `ADSP_CHUNK_DEST_UNKNOWN` 時無效（固定 0） |
| `flags` | `ADSP_CHUNK_DEST_UNKNOWN`、`ADSP_CHUNK_BRANCH_UNKNOWN` |

回傳值代表「這份計畫能不能直接拿來寫入」：

- `ADSP_OK`：每個 chunk 的來源與目的地都已確定。
- `ADSP_ERR_UNSUPPORTED`：計畫含 type 0 的 stage 0／1 entry（loader 特殊分支）。
- `ADSP_ERR_DEST_UNKNOWN`：來源側完整，但目的地寫入位址規格未給。
- `ADSP_ERR_CAPACITY`：`chunks` 容量不足，`*n` 是已寫入的數量。

非 `ADSP_OK` 時 `chunks` 仍會填好來源側欄位，但呼叫端不得直接寫入。
沒有 entry 屬於該 stage 時回 `ADSP_OK` 且 `*n = 0`。

## 推論（程式註解標「推論」）

1. **未列出的 slot 填 0。** 規格只說「維持初始停用值」，沒給數值。
2. **bit 31 讀成啟用位。** 公式固定把 bit 31 設 1；配合第 1 點，未列出的 slot 全 0 即停用。
3. **`pool` 限制在 1 bit。** 規格只定義 pool 0／1；非 0／1 的值只取 bit 0，stride 仍照公式（pool == 1 用 2，否則 4），避免蓋掉 bit 31。
4. **「loader 的 type 0 stage 0／1」讀成 entry 的地址空間 type。** 見〈未解問題〉第 3 項。
5. **entry `+0` 的高位元組忽略。** 規格只說 `+0`／`+1` 是 type 與 stage；做法與 `adsp-retail.py` 相同。
6. **codec 身分。** 規格以 [I] 推論 type 2 是 MP3、type 0 是 AAC-LC 的主要候選；本函式庫只把 `codec_type` 當成「哪一張表」，不依賴這個身分。

## 未解問題

1. **目的地寫入位址的換算。** 規格只說 type 1／2 走不同 IRAM bank、以 `0x22000000` 為原始基準配合 bank 偏移，
   以及 loader 用 `0x08153464` 把 DSP word 位址對到 ARM 區段；bank 偏移數值與位址轉換規則都沒給。
   因此 `adsp_load_plan` 目前只產出來源側與目的 type，目的地一律回 `ADSP_ERR_DEST_UNKNOWN`。
   驅動端要自己補上這一段，或等規格補齊後再改這裡。
2. **loader 的 type 0 stage 0／1 特殊分支細節。** 規格只說 stage 1 有截取低半字的分支、
   stage 0 有寫兩個 word 後跨 stride 的分支，沒寫條件與行為。API 回 `ADSP_ERR_UNSUPPORTED`，不猜測。
3. **「type 0」是 entry 的地址空間 type 還是 codec type 0。** 本函式庫讀成前者（兩張表各有一筆 stage 0／type 0 與一筆 stage 1／type 0）。
   若讀成後者，type 0 表的 type 1／2 兩筆也會受影響，判定範圍不同。
4. **bit 29。** 暫存器說明寫「三個單 bit 欄至 bits 31、30、29」，但公式只設定 bit 31 與 bit 30；
   bit 29 的來源與意義未給，本函式庫維持 0。
5. **節點 `+0` 起始值的單位與語義。** 規格說它是「地址運算的起始值」，stage 0 的 type 0 各節點起始值為 0、由 loader 依節點順序選址，
   但選址規則（起始位址、stride）與單位（word 或 byte）都沒給。
6. **宣告的 word 數（entry `+4`）與串列實際加總的關係。** 規格說來源大小以串列加總為準，沒說兩者必須相等，
   本函式庫不檢查（真韌體中兩者一致）。
7. **空表與零長度節點。** 規格沒說 entry 數 0 或 `count_words == 0` 是否合法；本函式庫接受空表，也接受零長度節點（長度 0 的 chunk）。
8. **固定上限。** `ADSP_MAX_ENTRIES = 64` 是零 malloc 的取捨，不是規格值；表頭宣告超過就回 `ADSP_ERR_FORMAT`。

## 測試

```sh
sh tests/run.sh
```

用 `cc -std=c99 -Wall -Wextra -Werror` 建置，路徑含空格也能跑。
建置產物放在 `tests/build/`，結束時會清掉。`CC` 環境變數可換編譯器。

1. **打包公式**：slot 表每一列都算一次，並用另一種寫法（逐欄位位元運算）交叉核對，
   兩者都要等於上表的期望十六進位值；再用 `adsp_region_map` 驗 18 筆的完整內容。
2. **合成假韌體**：256 bytes 的小 buffer，全部內容都是測試自己寫的。涵蓋正常解析、截斷、
   word 數過大（含乘 4 會溢位的 `0xffffffff`）、循環的 next 指標（雙節點、自環、三節點）、
   空串列、entry 數過大、位址低於基底與超出影像、NULL 參數。
3. **真韌體核對（選用）**：環境變數 `ADSP_FW` 指向的自備韌體檔 存在且
   SHA-256 等於 `fd95fb0e74998cd786e5daaab735fc79815a1c622f40fc4114aa4f948435b1f6` 才跑，
   否則 SKIP。只比對數字，不把韌體內容寫進任何檔案或輸出。
4. **變異測試**：見下節。

另有一次 AddressSanitizer 重建（編譯器不支援就 SKIP），用來確認邊界檢查真的擋住越界讀。

測試結果：`test_pack` 60 項、`test_parse` 48 項、`test_plan` 41 項、`test_firmware` 48 項檢查，全部通過。

## 變異測試輸出

三個變異體各自重跑整套單元測試，都必須失敗。變異體是 `adsp_fw.c` 的副本（用 `sed` 改一行），
原始檔不動。實際輸出：

```text
== 變異測試 ==
--- 變異：pool stride 對調 ---
  test_pack：失敗（預期）
      [FAIL] slot 3  codec 0/2 pool 0 期望值: 期望 0x84003e10 得到 0x84403e10
      [FAIL] slot 4  codec 0/2 pool 0 期望值: 期望 0x84005e20 得到 0x84805e20
      [FAIL] slot 5  codec 0/2 pool 0 期望值: 期望 0x84007e30 得到 0x84c07e30
  test_parse：通過（不該通過）
  test_plan：通過（不該通過）
  結果：已攔截
--- 變異：打包欄位位移錯一位 ---
  test_pack：失敗（預期）
      [FAIL] slot 2  codec 0/2 pool 0 期望值: 期望 0x84001e00 得到 0x88001e00
      [FAIL] slot 3  codec 0/2 pool 0 期望值: 期望 0x84003e10 得到 0x88003e10
      [FAIL] slot 4  codec 0/2 pool 0 期望值: 期望 0x84005e20 得到 0x88005e20
  test_parse：通過（不該通過）
  test_plan：通過（不該通過）
  結果：已攔截
--- 變異：next 指標不檢查循環 ---
  test_pack：通過（不該通過）
tests/run.sh: line 124: 56144 Alarm clock: 14         "$bin" > "$log" 2>&1
  test_parse：失敗（預期）
  test_plan：通過（不該通過）
  結果：已攔截
```

說明：

- 前兩個變異體只影響打包，`test_parse`／`test_plan` 不碰打包，所以照常通過；`test_pack` 的期望值把它們抓下來。
- 第三個變異體拿掉成環檢查後，解析會在循環串列上無窮迴圈；測試用 `alarm(10)` 看門狗終止，
  因此判定為失敗（上面那行 `Alarm clock` 的行程編號每次跑都不同）。

## 真韌體核對結果

只列數字（`type 2` 表在 `0x08678448`，`type 0` 表在 `0x08689c74`，兩張表各 4 個 entry）：

| 表 | stage / entry type | 片段數 | 來源 bytes | 來源包絡 |
|---|---|---:|---:|---|
| 2 | 0 / 0 | 4 | `0x90` | `[0x66fee0, 0x66ffa8)` |
| 2 | 0 / 1 | 25 | `0x143c` | `[0x66ff94, 0x671730)` |
| 2 | 0 / 2 | 24 | `0x1268` | `[0x671560, 0x672a4c)` |
| 2 | 1 / 0 | 4 | `0x5ea0` | `[0x6740ec, 0x679fbc)` |
| 0 | 0 / 0 | 4 | `0x98` | `[0x67887c, 0x67894c)` |
| 0 | 0 / 1 | 25 | `0x1a14` | `[0x67893c, 0x67a548)` |
| 0 | 0 / 2 | 77 | `0x7710` | `[0x67a4dc, 0x682258)` |
| 0 | 1 / 0 | 4 | `0x7f58` | `[0x684088, 0x68c018)` |

來源位元組總和：type 2 為 `0x85d4`，type 0 為 `0x11114`。全部與規格表格相符。

## 限制與保證

- 零 malloc；唯一的全域資料是 `static const` 的 slot 表。
- 所有讀取都先檢查 `fw_len`，不越界讀；節點串列一定會終止（成環回 `ADSP_ERR_CYCLE`）。
- 失敗時 `adsp_table_parse` 不改動 `out`；`adsp_region_map` 不支援的 codec 也不改動輸出。
- 原始碼、測試資料與本文件都不含任何 Apple 韌體位元組，只有規格文件裡的位址與數字。
