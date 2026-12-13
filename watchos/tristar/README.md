# TriStar 暫存器行為模型（WO-M9）

獨立的 C99 函式庫，模擬 TriStar（Lightning 偵測與 ID 晶片）在 I2C 上的暫存器行為。
零 malloc、無可變全域狀態、沒有平台相關標頭。給之後的 NanoEmu 裝置模型
（`nano7_tristar.c`，不在本單）與核心驅動測試共用。

## 1. 檔案

| 檔案 | 內容 |
|---|---|
| `tristar.h` | 暫存器位址、位元定義、型別、API |
| `tristar.c` | 狀態機實作 |
| `tests/run.sh` | 編譯並執行全部測試（`cc -std=c99 -Wall -Wextra -Werror`） |
| `tests/mutate.sh` | 工單測試 6 的變異測試（對暫存副本套用三個變異） |
| `tests/test_regs.c` | 工單測試 1：每個 [O] 暫存器的讀寫測試 + 未定義暫存器 |
| `tests/test_autoinc.c` | 工單測試 2：位址自動遞增 |
| `tests/test_rmw.c` | 工單測試 3：`ts_rmw` 改單一 nibble、reg 0x01 兩半編解碼 |
| `tests/test_scenario.c` | 工單測試 4：插入 EarPods → 中斷 → 讀狀態 → 0x0b → 拔除 → 中斷 → 0x00 |
| `tests/test_id.c` | ID 交易（0x74 / 0x70 / 沒插配件 / VBUS / reg 0x40） |
| `tests/test_reid.c` | 工單測試 5：re-ID（reg 0x05 = 2）與 reg 0x05 的其他寫入值 |
| `tests/test_irq.c` | 中斷線與 reg 0x0D 讀即清 |

## 2. 規格來源與標記約定

唯一依據：

- 本專案的硬體筆記（不在公開 repo） 第 1 節
  （§1.1 存取方式、§1.2 暫存器表、§1.3 ID 流程與配件 type、§1.4 中斷路徑）
  以及 §4 的自寫偽碼、§5 未解問題。
- the project's hardware notes (not in this repository) §3、§8。

對照表的標記欄：

- **[O]** = 在規格文件或工單裡直接看到（規格文件本身的 [O]/[I] 標記照抄；工單的規定也計入 [O]）。
- **[I]** = 推論。規格文件標 [I] 的行為、以及規格沒寫而由本模型決定的行為都算 [I]，
  程式註解裡一律寫「推論」。

規格沒寫的暫存器一律讀回 0、寫入只存不動作（工單規定）。

## 3. 規格表 → 程式 對照表

### 3.1 §1.1 存取方式

| 規格項目 | 出處 | 標記 | 程式位置 | 模型行為 |
|---|---|---|---|---|
| 寫：`ts_write(reg, val)` 送 2 bytes `{reg, val}` | §1.1 | [O] | `ts_i2c_write` / `ts_write_reg` | `buf[0]` 是位址，`buf[1..]` 依序寫入並自動遞增 |
| 讀：先寫 1 byte `reg`，再讀 N bytes | §1.1 | [O] | `ts_i2c_write`（n == 1）+ `ts_i2c_read` | n == 1 只設定位址指標 |
| 暫存器位址會自動遞增（讀 0x20 起 3 bytes） | §1.1 | [O] | `ts_next_reg` | 讀、寫都遞增 |
| 讀改寫 `ts_rmw(reg, mask, val)` = 讀 1 byte → `(old & ~mask) | (val & mask)` → 寫回 | §1.1 | [O] | `ts_rmw` | 三個 I2C 操作：寫位址、讀 1 byte、寫回 |
| 所有 TriStar 存取包在同一把 I2C 鎖內 | §1.1 | [O] | 未實作 | 模型不模擬鎖與執行緒，見 §8 |
| I2C1（0x3c900000）、7-bit 位址 0x1a | §0、§1.1 | [O] | 未實作 | 匯流排與位址由 NanoEmu 掛載時處理 |
| 位址 0xFF 之後繞回 0x00 | — | [I] | `ts_next_reg` | 推論 |
| 寫入後位址指標停在最後寫入位址的下一個 | — | [I] | `ts_i2c_write` | 推論 |
| `n == 0` 與 NULL 指標回傳錯誤碼 | — | [I] | `ts_i2c_write` / `ts_i2c_read` | 推論：`TS_ERR_EMPTY` / `TS_ERR_INVALID_ARG` |

### 3.2 §1.2 暫存器表

| 規格項目 | 出處 | 標記 | 程式位置 | 模型行為 |
|---|---|---|---|---|
| reg 0x01 lane mux：低 nibble = A 路（bit3 啟用、bit2:0 功能）、高 nibble = B 路（bit7 啟用、bit6:4 功能） | §1.2 | [O] | `regs[0x01]`、`ts_lane_fields` | R/W 純儲存；兩半編解碼由 `ts_lane_pack` / `ts_lane_unpack` 提供 |
| reg 0x01 = 0x00：關掉兩路 | §1.2 | [O] | `tests/test_scenario.c` | 驅動寫入，模型不代寫 |
| reg 0x01 = 0x0b：A 路功能 3 啟用、B 路關 | §1.2 | [O] | `TS_LANE_EARPODS`、`tests/test_scenario.c` | 驅動寫入，模型不代寫 |
| reg 0x02：lane 重設序列中寫 0 | §1.2 | [O] | `ts_write_reg` | 只存不動作 |
| reg 0x02 的語義（用途不明） | §1.2 | [I] | `ts_write_reg` | 推論：只存不動作，讀回 0 |
| reg 0x05 寫 2 = 硬體 re-ID（`ts_reid`） | §1.2 | [O] | `ts_reid` → `ts_id_run` | 觸發一次硬體 ID |
| reg 0x05 寫 4 = 終止進行中的 ID 交易（配合 reg 0x41 = 1） | §1.2 | [O] | `ts_write_reg` | 寫入值有定義 |
| reg 0x05 寫 4 的語義 | §1.2 | [I] | `ts_write_reg` | 推論：模型沒有進行中的交易 → 只存不動作 |
| reg 0x05 另有一處寫入任意值、非 0 時等 18 ms | §1.2 | [O] | `ts_write_reg` | 寫入值只存 |
| reg 0x05 任意值的 18 ms 等待 | §1.2 | [I] | 未實作 | 推論：等待是驅動端行為，模型不模擬時間 |
| reg 0x06 bit1:0 = 開機時的 ID 狀態 | §1.2 | [O] | `ts_read_reg` | 讀取 |
| reg 0x06 的語義 | §1.2 | [I] | `ts_read_reg` | 推論：模型沒有開機 ID 狀態來源，固定回 0 |
| reg 0x0B bit0 = ID 匯流排忙 | §1.2 | [O] | `ts_read_reg` | 讀取 |
| reg 0x0B「忙」的語義 | §1.2 | [I] | `ts_read_reg` | 推論：交易在寫 0x40 的同一呼叫內完成 → 固定回 0 |
| reg 0x0C bit2 = 0 表示有配件插入（`ts_condet()`） | §1.2 | [O] | `ts_condet_value` | 有配件 0x00、沒插 0x04 |
| reg 0x0C bit2:0 == 3 表示 VBUS/USB 類來源（`ts_vbus_present`） | §1.2 | [O] | `ts_condet_value`、`TS_ACC_VBUS` | VBUS 來源回 0x03 |
| reg 0x0C bit6 = 插頭方向（type 解碼時選 A/B 路） | §1.2 | [O] | `ts_condet_value`、`ts_set_orientation` | bit6 依 `orientation` 設定 |
| reg 0x0C bit6 = 方向的語義與預設值 | §1.2 | [I] | `ts_init`、`ts_set_orientation` | 推論：預設 0 = A 路，非 0 = B 路 |
| reg 0x0C bit2 = 1 時 bit1:0 的值 | — | [I] | `ts_condet_value` | 推論：填 0 → 0x04 |
| reg 0x0D bit0 = 插拔/VBUS 變化 | §1.2 | [O] | `ts_plug` / `ts_unplug` | 立 bit0 |
| reg 0x0D bit2 = 另一事件（用途不明） | §1.2 | [O] | 無 | 模型不產生 |
| reg 0x0D bit2 沒有觸發來源 | — | [I] | 無 | 推論：模型不產生 bit2 |
| reg 0x0D bit3 = ID 回應資料已到 | §1.2 | [O] | `ts_id_run` | 回應成功時設 bit3 |
| reg 0x0D bit4 = ID 交易完成 | §1.2 | [O] | `ts_id_run` | 回應成功或「不期待回應」時設 bit4 |
| reg 0x0D bit5 = ID 交易錯誤/逾時 | §1.2 | [O] | `ts_id_run` | 交易失敗時設 bit5 |
| reg 0x0D 讀即清 | §1.2、§5 | [I] | `ts_read_reg` | 推論：讀一次全部清掉 |
| reg 0x0D 原廠只讀不寫 | §1.2 | [O] | `ts_write_reg` | 寫入不改變中斷狀態 |
| reg 0x0D 各位元名稱 | §1.2 | [I] | `tristar.h` `TS_IRQ_*` | 推論命名 |
| reg 0x20–0x3F 寫 = ID TX buffer（命令位元組寫 0x20，最多 32 bytes） | §1.2 | [O] | `ts_write_reg` | 寫進共用 buffer |
| reg 0x20–0x3F 讀 = ID RX buffer（與 TX 共用空間） | §1.2 | [O] | `ts_read_reg`、`idbuf` | 讀同一塊 buffer |
| 回應放在 0x3F−n..0x3F、倒序、命令位元組在最後讀到的位置 | §1.2、§4 | [O] | `ts_rx_store` | `0x3F−n+i` 存 `data[n−1−i]`、`0x3F` 存命令 |
| reg 0x40 寫 `2n − 1` 開始交易（0x74 + 2 bytes 寫 5） | §1.2 | [O] | `ts_write_reg` | 奇數值啟動交易 |
| reg 0x40 非 `2n − 1`（偶數、0）的寫入 | — | [I] | `ts_write_reg` | 推論：不啟動交易、不產生中斷 |
| reg 0x41 寫：bits5:1 = 期望的回應長度 | §1.2 | [O] | `ts_write_reg` | `expect_len` |
| reg 0x41 讀：bits5:1 = 實際收到的回應長度 | §1.2 | [O] | `ts_read_reg` | `(rx_len << 1) & 0x3E` |
| reg 0x41 其他 bit 讀回 0 | — | [I] | `ts_read_reg` | 推論 |

### 3.3 §1.3 ID 流程與配件 type

| 規格項目 | 出處 | 標記 | 程式位置 | 模型行為 |
|---|---|---|---|---|
| 插入 → reg 0x0D bit0 → 去彈跳 50 ms → attach 處理 | §1.3 | [O] | `ts_plug` | 立 bit0 |
| 50 ms 去彈跳、100 ms 逾時 | §1.3 | [I] | 未實作 | 推論：模型沒有時間軸 |
| 送 ID 0x74：TX = `74, (id>>2)&0xff, id&0xff`，0x41 = 0x0c，0x40 = 5 | §1.3 | [O] | `tests/test_id.c` | 測試覆蓋 |
| 回應必須是命令 0x75、長度 6，否則做 re-ID（reg 0x05 = 2） | §1.3 | [O] | `tests/test_id.c`、`tests/test_reid.c` | 模型回 0x75 + 6 bytes |
| type 解碼表（idx → type / lane） | §1.3 | [O] | `tests/test_id.c` | 模型不解碼（驅動端）；測試以 b0 = 0x04 對照 idx 2 → type 1 |
| EarPods 回應 b0 = 0x04 | §1.3 | [I] | `ts_profiles` | 推論：由 idx 2 / type 1 / lane A=3（與 reg 0x01 = 0x0b 一致）反推 |
| EarPods 回應 b1..b5 = 0 | §1.3 | [I] | `ts_profiles` | 推論：規格沒有給值 |
| VBUS/USB 來源沒有 ID 回應 | §1.3 | [I] | `ts_profiles` | 推論：不回應 → bit5 |
| 配件電源 = ID 命令 0x70，0x41 = 0（不期待回應） | §1.3 | [O] | `tests/test_id.c` | 不期待回應時只有 bit4 |
| 「不期待回應」時不設 bit3 | — | [I] | `ts_id_run` | 推論 |
| ID 交易的前提是 condet 成立，否則回錯 | §1.3 | [O] | `ts_id_run` | 沒插配件 → 錯誤 |
| 沒插配件 / 配件無回應對應 reg 0x0D bit5 | — | [I] | `ts_id_run` | 推論 |
| 每次 ID 交易開始先清掉舊的 bit3/bit4/bit5 與 `rx_len` | — | [I] | `ts_id_run` | 推論；插拔 bit0 與 bit2 不動 |
| 模型不檢查 TX 命令位元組與長度 | — | [I] | `ts_id_run` | 推論：規格沒說哪些命令會轉給配件 |
| 期望長度與實際不符不判錯，reg 0x41 回報實際長度 | — | [I] | `ts_id_run` | 推論 |
| re-ID 由硬體自行對配件做 ID，不經 TX buffer、不看期望長度 | §1.2 | [I] | `ts_reid` | 推論 |
| re-ID 不改 lane、不動 TX buffer | — | [I] | `ts_reid` / `ts_id_run` | 推論（`tests/test_reid.c` 覆蓋） |
| 插入 / 拔除不重設 ID 結果（reg 0x41、RX buffer） | — | [I] | `ts_plug` / `ts_unplug` | 推論 |
| 插入 / 拔除不動 reg 0x01（lane 由驅動寫入） | §1.2 | [O] | `ts_plug` / `ts_unplug` | 規格裡 0x01 的寫入都是原廠驅動動作 |
| 狀態沒變（重複插入同一種配件、沒插時拔除）不立 bit0 | — | [I] | `ts_plug` / `ts_unplug` | 推論 |
| `ts_plug` 傳入未知的配件種類視同拔除 | — | [I] | `ts_plug` | 推論 |

### 3.4 §1.4 中斷路徑

| 規格項目 | 出處 | 標記 | 程式位置 | 模型行為 |
|---|---|---|---|---|
| TriStar INT → PMU（I2C1 0x73）IRQ 狀態 reg 4 bit2 → SoC GPIO 0x56 | §1.4 | [O] | `ts_irq_pending` | 對應這條中斷線的狀態 |
| TriStar 任務讀 reg 0x0D 依 §1.2 分派 | §1.4 | [O] | `ts_read_reg` | 讀過後中斷線釋放 |
| `ts_irq_pending` = reg 0x0D 有未讀的位元 | — | [I] | `ts_irq_pending` | 推論：只算 TriStar 這一端 |
| PMU reg 0x0D bit2 遮罩（set(1) 清 bit2、set(0) 設 bit2） | §1.4 | [I] | 未實作 | 推論：PMU 暫存器不在本模型，見 §8 |

### 3.5 工單規定

| 規格項目 | 出處 | 標記 | 程式位置 | 模型行為 |
|---|---|---|---|---|
| 規格沒寫的暫存器一律讀回 0 | 工單 | [O] | `ts_read_reg` | 0x00、0x03、0x04、0x07–0x0A、0x0E–0x1F、0x42–0xFF |
| 規格沒寫的暫存器寫入只存不動作 | 工單 | [O] | `ts_write_reg` | 存進 `regs[]`，不產生任何效果 |
| 規格只定義寫入的暫存器（0x02、0x05、0x40）讀回 0 | 工單 | [O] | `ts_read_reg` | 讀回 0 |
| 零 malloc、無全域可變狀態 | 工單 | [O] | `tristar.c` | 狀態全在 `ts_state`；配件表是 `static const` |
| 不引入任何 Apple 二進位資料 | 工單 | [O] | 全部檔案 | 只有規格文件裡的語義與自寫程式碼 |

### 3.6 統計

對照表共 **75 列**：[O] **44** 列、[I] **31** 列（用 `grep` 數本表「標記」欄的 [O] 與 [I] 得出，本行不計入）。

## 4. 模型行為摘要

- **插入 / 拔除**：`ts_plug` / `ts_unplug` 改連接狀態並立 reg 0x0D bit0。模型不代寫 reg 0x01，
  也不清 ID 結果；狀態沒變就不立 bit0。
- **reg 0x0C**：沒插 0x04、EarPods 0x00、VBUS 0x03；bit6 由 `ts_set_orientation` 控制。
- **reg 0x0D**：讀即清。bit0 插拔、bit3/bit4 ID 成功、bit5 ID 失敗；bit2 模型不產生。
- **ID 交易**：寫 reg 0x40 的奇數值（`2n − 1`）時，交易在同一個呼叫內完成。
  配件有回應 → bit3 + bit4、reg 0x41 讀回實際長度、回應寫進 0x3F−n..0x3F（倒序）；
  期望長度 0 → 只有 bit4；沒插配件或配件無回應 → bit5。
- **re-ID**：寫 reg 0x05 = 2 由硬體自行對配件做一次 ID，結果與寫 0x40 相同；
  先清掉舊的 bit3/bit4/bit5 與 `rx_len`；不經 TX buffer、不看期望長度、不改 lane。
- **reg 0x05 = 4 與任意值**：只存不動作。**reg 0x02**：只存不動作。
  **reg 0x06 / 0x0B**：固定讀 0。**reg 0x0D 寫入**：不改變中斷狀態。
- **0x20–0x3F**：TX 與 RX 共用同一塊 32 bytes；回應只覆寫 0x3F−n..0x3F。

## 5. 工單最少 API 之外的補充

工單列的 API（`ts_init`、`ts_i2c_write`、`ts_i2c_read`、`ts_plug`、`ts_unplug`、
`ts_irq_pending`）全部實作。另外加了下面幾項，都是規格或工單測試直接需要的：

| 補充 | 理由 |
|---|---|
| `ts_rmw` | 工單測試 3 指定要測 `ts_rmw` 序列；規格 §1.1 有定義 |
| `ts_lane_pack` / `ts_lane_unpack` | reg 0x01 兩半的編解碼（§1.2 [O]）；工單測試 6 的變異 (b) 需要有程式可以對調 |
| `ts_set_orientation` | reg 0x0C bit6（§1.2），讓驅動測試能覆蓋 A/B 兩路；標 [I] |
| `TS_ACC_VBUS` | reg 0x0C bit2:0 == 3 的 VBUS/USB 來源（§1.2 [O]） |
| `tests/mutate.sh` | 工單測試 6 的變異測試 |

## 6. 測試與執行

```sh
sh "src/watchos/tristar/tests/run.sh"      # 全部測試
sh "src/watchos/tristar/tests/mutate.sh"   # 變異測試
```

`run.sh` 用 `cc -std=c99 -Wall -Wextra -Werror`，所有路徑都加引號，路徑含空格也能跑。
`TS_LIB_C` 環境變數可以換掉 `tristar.c`（`mutate.sh` 用它注入變異後的副本）。

最近一次結果：

| 測試 | 對應工單 | 結果 |
|---|---|---|
| test_regs | 測試 1 | PASS=34 FAIL=0 |
| test_autoinc | 測試 2 | PASS=40 FAIL=0 |
| test_rmw | 測試 3 | PASS=26 FAIL=0 |
| test_scenario | 測試 4 | PASS=13 FAIL=0 |
| test_id | 測試 1、5 的 ID 部分 | PASS=27 FAIL=0 |
| test_reid | 測試 5 | PASS=26 FAIL=0 |
| test_irq | 中斷線、變異 (c) | PASS=17 FAIL=0 |
| **合計** | | **PASS=183 FAIL=0，RESULT: ALL PASS** |

工單測試 4 的每一步檢查值與出處（`tests/test_scenario.c` 會逐行印出）：

| 步驟 | 檢查值 | 出處 |
|---|---|---|
| 插入 EarPods | `ts_irq_pending = 1` | §1.2 reg 0x0D bit0、§1.4 |
| 讀狀態 | reg 0x0C = 0x00 | §1.2 bit2 = 0 有配件插入 |
| 讀狀態 | reg 0x0D = 0x01 | §1.2 bit0 = 插拔/VBUS 變化 |
| 讀狀態後 | `ts_irq_pending = 0` | §1.4 TriStar 任務讀 reg 0x0D；讀即清 [I] |
| 寫 reg 0x01 = 0x0b | 讀回 0x0b | §1.2 A 路功能 3 啟用、B 路關 |
| 拔除 | `ts_irq_pending = 1`、reg 0x0C = 0x04、reg 0x0D = 0x01 | §1.2 bit0、bit2 = 1、bit1:0 = 0 [I] |
| 寫 reg 0x01 = 0x00 | 讀回 0x00 | §1.2 關掉兩路 |

## 7. 變異測試輸出

```
========================================
MUTATION a-no-auto-increment
----------------------------------------
--- run.sh 輸出（節錄）---
  FAIL: 0x20..0x3F 讀回寫入值（共用 buffer）
  FAIL: 0x20 讀回 = 0xaa (expected 0x74)
  FAIL: 0x22 讀回 = 0x00 (expected 0x01)
  FAIL: 0x23 讀回 = 0x00 (expected 0xaa)
  FAIL: 一次讀的第 1 byte = 0xaa (expected 0x74)
  FAIL: 一次讀的第 2 byte = 0xaa (expected 0x00)
  FAIL: 一次讀的第 3 byte = 0xaa (expected 0x01)
  FAIL: 0x20 內容沒被改動 = 0xaa (expected 0x74)
  FAIL: t 0x20 = 0x00 (expected 0x74)
  FAIL: 寫入繞回後 reg 0x01 = 0x00 (expected 0x0b)
  FAIL: 讀取繞回 0x01 = 0x00 (expected 0x0b)
  FAIL: raw[6]（0x3F）= 回應命令 = 0x00 (expected 0x75)  [§1.2 回應命令位元組在最後讀到的位置]
  FAIL: raw[5]（0x3E）= data[0] = 0x00 (expected 0x04)  [§1.2 回應倒序、原廠讀出後反轉]
  FAIL: b0 = 0x04 → idx 2 → type 1（MikeyBus 類）  [§1.3 idx = b0[4:3]<<2 | b0[2]<<1 | (b0[1:0] != 0)]
  FAIL: 0x20 仍是 TX 命令 = 0x01 (expected 0x74)  [§1.2 TX/RX 共用空間]
  FAIL: 0x22 仍是 TX 資料 = 0x00 (expected 0x01)  [§1.2 TX/RX 共用空間]
  FAIL: re-ID 回應命令（0x3F）= 0x00 (expected 0x75)  [§1.2 命令位元組在最後讀到的位置]
  FAIL: re-ID 回應 data[0]（0x3E）= 0x00 (expected 0x04)  [§1.2 倒序]
  FAIL: re-ID 不動 TX buffer = 0x01 (expected 0x74)  [§1.2 TX/RX 共用空間]
  FAIL: 寫 reg 0x05 後回應命令仍在 = 0x00 (expected 0x75)  [§1.2]
TOTAL: PASS=163 FAIL=20
RESULT: FAILED (4 suite(s) failed)
MUTATION a-no-auto-increment: DETECTED (run.sh exit=1，測試如預期失敗)
========================================
MUTATION b-lane-halves-swapped
----------------------------------------
--- run.sh 輸出（節錄）---
  FAIL: pack A enable func 3 = 0xb0 (expected 0x0b)
  FAIL: pack B enable func 3 = 0x0b (expected 0xb0)
  FAIL: pack A 關閉 = 0x0b (expected 0x00)
  FAIL: pack A 不影響 B = 0xb0 (expected 0xbb)
  FAIL: pack B 不影響 A = 0x0a (expected 0xab)
  FAIL: pack A func 只取 3 bit = 0xf0 (expected 0x0f)
  FAIL: pack B func 只取 3 bit = 0x0f (expected 0xf0)
  FAIL: unpack 0x0b A → enable=1 func=3
  FAIL: unpack 0x0b B → enable=0 func=0
  FAIL: unpack 0xb0 B → enable=1 func=3
  FAIL: unpack 0xa7 A → enable=0 func=7
  FAIL: unpack 0xa7 B → enable=1 func=2
  FAIL: unpack 允許 enable = NULL
  FAIL: reg 0x01 = 0x00 (expected 0x0b)
TOTAL: PASS=169 FAIL=14
RESULT: FAILED (1 suite(s) failed)
MUTATION b-lane-halves-swapped: DETECTED (run.sh exit=1，測試如預期失敗)
========================================
MUTATION c-irq-clear-condition
----------------------------------------
--- run.sh 輸出（節錄）---
  FAIL: 讀 reg 0x0D 後中斷線釋放  [讀即清 [I]]
  FAIL: 寫 reg 0x05 = 4 不產生中斷  [§1.2 寫 4 = 終止進行中的 ID 交易；模型沒有進行中的交易 [I]]
  FAIL: 寫 reg 0x05 = 1 不產生中斷  [§1.2 另有一處寫入任意值、非 0 時等 18 ms；模型不模擬時間 [I]]
  FAIL: 讀過一次後再讀 = 0x18 (expected 0x00)  [讀即清 [I]]
TOTAL: PASS=179 FAIL=4
RESULT: FAILED (3 suite(s) failed)
MUTATION c-irq-clear-condition: DETECTED (run.sh exit=1，測試如預期失敗)
========================================
MUTATION SUMMARY: detected=3 / 3
RESULT: ALL MUTANTS DETECTED
```

變異內容（都在 `tristar.c` 的暫存副本上，用 `sed` 套用）：

| 變異 | 改動 |
|---|---|
| (a) 把自動遞增拿掉 | `ts_next_reg()` 的 `return (uint8_t)(reg + 1u);` → `return reg;` |
| (b) 把 lane 兩半對調 | `ts_lane_fields()` 的 `if (lane == TS_LANE_B) {` → `if (lane != TS_LANE_B) {` |
| (c) 把中斷清除條件改掉 | 讀 reg 0x0D 的 `s->irq = 0u;` → `s->irq &= (uint8_t)~0x01u;`（只清 bit0） |

## 8. 未解問題

1. **PMU 端不在模型內**：PMU（I2C1 0x73）的 IRQ 狀態 reg 1..4、寫回清除、reg 0x0D bit2 遮罩都沒模擬。
   `ts_irq_pending` 只代表 TriStar INT → PMU reg 4 bit2 → GPIO 0x56 這條線在 TriStar 端的狀態。
   NanoEmu 要自己接 PMU 模型。
2. **reg 0x0D 是否讀即清**：規格 §5 未解問題 3，模型採讀即清。
3. **reg 0x0B 永遠不忙、reg 0x05 = 4 沒有可觀察效果**：模型沒有時間軸，交易在寫 reg 0x40 的同一呼叫內完成。
   所以驅動裡「送新 ID 前若忙，先寫 0x41 = 1、0x05 = 4 終止」這條路徑在本模型測不到。
   要測需要加「交易進行中」狀態與完成鉤子。
4. **EarPods 的 ID 回應只有 b0 = 0x04 有依據**；b1..b5 填 0。§1.3 step 4 列出的 b1/b2 欄位沒有語義，實際值未知。
5. **VBUS/USB 來源是否會回 ID 回應**未知，模型設為不回應（→ bit5）。
6. **reg 0x06 開機 ID 狀態**固定回 0；實際開機值與 bootloader 留下的上一筆請求未知。
7. **reg 0x0C bit6 的極性**（0 = A 路）由 §1.3 的「方向 bit=0 / 1」對照表與 EarPods 的 0x0b 推得，未經真機確認。
8. **reg 0x02、reg 0x0D bit2、reg 0x05 任意值、lane 功能 1 / 2 的意義**未知（規格 §5 未解問題 2）。
9. **TX/RX 共用空間的覆寫行為**：模型用單一 32-byte buffer，寫 TX 會覆蓋同位址的 RX 資料；
   真實硬體是否如此未確認。
10. **模型不驗證 TX 命令位元組與長度**：規格沒有說哪些命令 TriStar 會轉給配件。
11. **時間相關行為不模擬**：50 ms 去彈跳、100 ms 逾時、18 ms 等待。
12. **I2C 鎖不模擬**（§1.1）。
13. **插入 / 拔除是否重設 ID 結果**（reg 0x41、RX buffer）規格沒寫，模型不動。
14. **所有結論未經模擬器或真機驗證**（規格 §5 未解問題 7）。
