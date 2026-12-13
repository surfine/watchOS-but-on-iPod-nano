# `src/watchos/mikeybus` — MikeyBus 封包 C 函式庫

獨立、可移植的 C99 函式庫，負責 Lightning EarPods 的 MikeyBus 封包組裝、解析、CRC 與 ACK。
只做純資料處理：**不碰任何硬體暫存器、不用 malloc、不用可變全域狀態、不用平台相關標頭**
（只 include `<stddef.h>` 與 `<stdint.h>`）。之後核心驅動會直接引用它。

---

## 檔案架構

- [`mikeybus.h`](mikeybus.h)：公開標頭（wire 常數、錯誤碼、`mb_packet`、API 宣告）。
- [`mikeybus.c`](mikeybus.c)：CRC-16/ARC、`mb_build`、`mb_parse`、`mb_build_ack`、`mb_is_ack` 實作。
- [`tests/run.sh`](tests/run.sh)：用 `cc -std=c99 -Wall -Wextra -Werror` 編譯並執行全部測試。
- [`tests/test_crc.c`](tests/test_crc.c)：CRC 測試向量與檢查值。
- [`tests/test_roundtrip.c`](tests/test_roundtrip.c)：build → parse 往返與完整 wire 向量。
- [`tests/test_errors.c`](tests/test_errors.c)：錯誤路徑。
- [`tests/test_ack.c`](tests/test_ack.c)：ACK 組裝與辨識。
- [`tests/mutate.sh`](tests/mutate.sh)：變異測試（只改暫存副本，不動 repo 檔案）。

---

## 規格出處（唯一依據）

the project's hardware notes (not in this repository)：

| 章節 | 內容 |
|---|---|
| §0 摘要表 | wire = **5 byte header** + payload + 2 byte CRC；CRC-16/ARC；ACK 格式 |
| §3.1 | TX wire 格式（w[0..N+6]，總長 N+7） |
| §3.2 | CRC：反射多項式 0xA001、初值 0、無 xorout、涵蓋 w[0..N+4]、高位元組先送 |
| §3.3 | ACK `00 00 00 02 seq CRC_H CRC_L`；RX 讀取與分派規則 |
| §3.4 | 測試向量（驗證程式 `lightning-crc-check.c`） |

測試向量原樣取自同目錄的 `lightning-crc-check.c`。標記慣例：**[O]** = 規格文件標示為反組譯或資料直接看到；
**[I]** = 推論（程式註解中已標明）。本函式庫不含任何 Apple 程式碼或二進位資料。

### wire 格式 [O §3.1]

| 位移 | 欄位 |
|---|---|
| w[0] | 0 |
| w[1] | payload 長度 N（1 byte，上限 255） |
| w[2] | sub：0x00 = 標準命令，0xFF = CS46L05 vendor 通道 |
| w[3] | 0x40（主機送出的資料封包） |
| w[4] | 序號 |
| w[5..N+4] | payload |
| w[N+5] | CRC 高位元組 |
| w[N+6] | CRC 低位元組 |

總長 N+7。ACK 為 `00 00 00 02 seq CRC_H CRC_L`，CRC 一樣涵蓋前 5 byte [O §3.3]。

---

## API

| 函式 | 回傳 | 說明 |
|---|---|---|
| `uint16_t mb_crc16(const uint8_t *p, size_t n)` | CRC 值 | CRC-16/ARC（0xA001 反射、初值 0、無 xorout）。`p == NULL` 或 `n == 0` 回傳 0（此函式沒有錯誤通道） |
| `int mb_build(uint8_t sub, uint8_t seq, const uint8_t *payload, size_t n, uint8_t *out, size_t cap)` | 總長 N+7 或負錯誤碼 | 組主機資料封包。容量不足時不寫入任何 byte |
| `int mb_parse(const uint8_t *wire, size_t len, mb_packet *out)` | `MB_OK` 或負錯誤碼 | 驗長度（`len == w[1] + 7`）與 CRC；`out->payload` 指向 wire 內部，不複製 |
| `int mb_build_ack(uint8_t seq, uint8_t out[7])` | 7 或負錯誤碼 | 組 ACK |
| `int mb_is_ack(const uint8_t *wire, size_t len, uint8_t *seq)` | 1 / 0 / 負錯誤碼 | 1 = 是 ACK（`seq` 非 NULL 時寫入 w[4]）；0 = 不是 ACK；負值 = 參數錯誤 |

### 錯誤碼（`mb_err_t`）

| 錯誤碼 | 數值 | 意義 |
|---|---|---|
| `MB_OK` | 0 | 成功 |
| `MB_ERR_INVALID_ARG` | -1 | NULL 指標或矛盾的參數 |
| `MB_ERR_BUF_TOO_SMALL` | -2 | 呼叫端輸出緩衝區容量不足 |
| `MB_ERR_TOO_LONG` | -3 | payload 長度超過 w[1] 可表示的範圍（> 255） |
| `MB_ERR_TRUNCATED` | -4 | 輸入長度不足一個最小封包（< 7） |
| `MB_ERR_LENGTH_MISMATCH` | -5 | w[1] 長度欄位與實際長度不合 |
| `MB_ERR_BAD_CRC` | -6 | CRC 不符 |

### `mb_is_ack` 的判定條件 [O §3.3]

`len == 7`、`w[0..2] == 0`、`w[3]` 低 nibble == 2、CRC 正確。
長度、欄位或 CRC 不符一律回 0（不是 ACK），只有 `wire == NULL` 回負值。

### 常數

`MB_HEADER_LEN` 5、`MB_CRC_LEN` 2、`MB_MIN_WIRE_LEN` 7、`MB_ACK_LEN` 7、`MB_MAX_PAYLOAD` 255、
`MB_RX_MAX_PAYLOAD` 0x95、`MB_SUB_STANDARD` 0x00、`MB_SUB_VENDOR` 0xFF、
`MB_FLAG_HOST_DATA` 0x40、`MB_FLAG_ACK` 0x02、`MB_FLAG_NIBBLE_MASK` 0x0F、`MB_FLAG_RESYNC` 0x80。

---

## 測試

```sh
sh "src/watchos/mikeybus/tests/run.sh"
```

路徑含空格也能跑（腳本內所有路徑變數都加引號）。`MB_LIB_C` 環境變數可替換被測的 `mikeybus.c`
（`tests/mutate.sh` 用它注入變異副本）。

### `tests/run.sh` 完整輸出

```
== Building test_crc (cc -std=c99 -Wall -Wextra -Werror)
== Running test_crc
  PASS: GetDeviceInfo seq=0 CRC=82D4 (expected 82D4), covered=7, wire=9, order=high/low
  PASS: GetDeviceInfo seq=1 CRC=4285 (expected 4285), covered=7, wire=9, order=high/low
  PASS: ACK seq=0 CRC=6001 (expected 6001), covered=5, wire=7, order=high/low
PASS=7 FAIL=0
== Building test_roundtrip (cc -std=c99 -Wall -Wextra -Werror)
== Running test_roundtrip
  PASS: roundtrip N=0 sub=0x00 (N=0, sub=00, seq=00, wire=7)
  PASS: roundtrip N=1 sub=0x00 (N=1, sub=00, seq=00, wire=8)
  PASS: roundtrip N=255 sub=0x00 (N=255, sub=00, seq=00, wire=262)
  PASS: roundtrip N=0 sub=0xFF (N=0, sub=FF, seq=00, wire=7)
  PASS: roundtrip N=1 sub=0xFF (N=1, sub=FF, seq=00, wire=8)
  PASS: roundtrip N=255 sub=0xFF (N=255, sub=FF, seq=00, wire=262)
  PASS: roundtrip N=3 sub=0xFF seq=0xFF (N=3, sub=FF, seq=FF, wire=10)
PASS=9 FAIL=0
== Building test_errors (cc -std=c99 -Wall -Wextra -Werror)
== Running test_errors
PASS=19 FAIL=0
== Building test_ack (cc -std=c99 -Wall -Wextra -Werror)
== Running test_ack
PASS=10 FAIL=0
----------------------------------------
TOTAL: PASS=45 FAIL=0
RESULT: ALL PASS
```

測試涵蓋：4 組 CRC 向量（82D4 / 4285 / 6001 / BB3D）與空輸入、covered 範圍內每個 bit 翻轉都會改變 CRC；
N = 0 / 1 / 255 × sub 0x00 / 0xFF 的往返與兩筆完整 wire 逐 byte 比對；
CRC 錯一個 bit（逐一翻轉每個 byte 的每個 bit）、長度欄位與實際長度不合、cap 不夠、n > 255、輸入過短、NULL 參數；
ACK 組裝與辨識。

---

## 變異測試

```sh
sh "src/watchos/mikeybus/tests/mutate.sh"
```

三個變異各自套用在 `mikeybus.c` 的暫存副本上（repo 內的檔案不被修改），再重跑 `tests/run.sh`，
每次都必須失敗；原始碼未變動時 `run.sh` 通過（見上方輸出）。

### (a) 多項式改成 0x8005

```
========================================
MUTATION a-polynomial-0x8005
----------------------------------------
== Building test_crc (cc -std=c99 -Wall -Wextra -Werror)
== Running test_crc
  FAIL: GetDeviceInfo seq=0 CRC=F294 (expected 82D4), covered=7, wire=9, order=high/low
  FAIL: GetDeviceInfo seq=1 CRC=0259 (expected 4285), covered=7, wire=9, order=high/low
  FAIL: ACK seq=0 CRC=972B (expected 6001), covered=5, wire=7, order=high/low
  FAIL: check string "123456789" -> BB3D
PASS=3 FAIL=4
== Building test_roundtrip (cc -std=c99 -Wall -Wextra -Werror)
== Running test_roundtrip
  PASS: roundtrip N=0 sub=0x00 (N=0, sub=00, seq=00, wire=7)
  PASS: roundtrip N=1 sub=0x00 (N=1, sub=00, seq=00, wire=8)
  PASS: roundtrip N=255 sub=0x00 (N=255, sub=00, seq=00, wire=262)
  PASS: roundtrip N=0 sub=0xFF (N=0, sub=FF, seq=00, wire=7)
  PASS: roundtrip N=1 sub=0xFF (N=1, sub=FF, seq=00, wire=8)
  PASS: roundtrip N=255 sub=0xFF (N=255, sub=FF, seq=00, wire=262)
  PASS: roundtrip N=3 sub=0xFF seq=0xFF (N=3, sub=FF, seq=FF, wire=10)
  FAIL: build GetDeviceInfo seq=0 == 00 02 00 40 00 02 01 82 D4
  FAIL: build GetDeviceInfo seq=1 == 00 02 00 40 01 02 01 42 85
PASS=7 FAIL=2
== Building test_errors (cc -std=c99 -Wall -Wextra -Werror)
== Running test_errors
PASS=19 FAIL=0
== Building test_ack (cc -std=c99 -Wall -Wextra -Werror)
== Running test_ack
  FAIL: build_ack seq=0 == 00 00 00 02 00 60 01
PASS=9 FAIL=1
----------------------------------------
TOTAL: PASS=38 FAIL=7
RESULT: FAILED (3 suite(s) failed)
MUTATION a-polynomial-0x8005: DETECTED (run.sh exit=1，測試如預期失敗)
```

### (b) CRC 位元組序對調

```
========================================
MUTATION b-crc-byte-order
----------------------------------------
== Building test_crc (cc -std=c99 -Wall -Wextra -Werror)
== Running test_crc
  PASS: GetDeviceInfo seq=0 CRC=82D4 (expected 82D4), covered=7, wire=9, order=high/low
  PASS: GetDeviceInfo seq=1 CRC=4285 (expected 4285), covered=7, wire=9, order=high/low
  PASS: ACK seq=0 CRC=6001 (expected 6001), covered=5, wire=7, order=high/low
PASS=7 FAIL=0
== Building test_roundtrip (cc -std=c99 -Wall -Wextra -Werror)
== Running test_roundtrip
  FAIL: roundtrip N=0 sub=0x00 (N=0, sub=00, seq=00, wire=7)
  FAIL: roundtrip N=1 sub=0x00 (N=1, sub=00, seq=00, wire=8)
  FAIL: roundtrip N=255 sub=0x00 (N=255, sub=00, seq=00, wire=262)
  FAIL: roundtrip N=0 sub=0xFF (N=0, sub=FF, seq=00, wire=7)
  FAIL: roundtrip N=1 sub=0xFF (N=1, sub=FF, seq=00, wire=8)
  FAIL: roundtrip N=255 sub=0xFF (N=255, sub=FF, seq=00, wire=262)
  FAIL: roundtrip N=3 sub=0xFF seq=0xFF (N=3, sub=FF, seq=FF, wire=10)
  FAIL: build GetDeviceInfo seq=0 == 00 02 00 40 00 02 01 82 D4
  FAIL: build GetDeviceInfo seq=1 == 00 02 00 40 01 02 01 42 85
PASS=0 FAIL=9
== Building test_errors (cc -std=c99 -Wall -Wextra -Werror)
== Running test_errors
PASS=19 FAIL=0
== Building test_ack (cc -std=c99 -Wall -Wextra -Werror)
== Running test_ack
  FAIL: build_ack seq=0 == 00 00 00 02 00 60 01
  FAIL: is_ack 辨識自己組的 ACK 並取回 seq=0xAB
  FAIL: is_ack 的 seq 指標可為 NULL
  FAIL: parse 接受 ACK 封包（N=0、flags=0x02、seq=0xAB）
PASS=6 FAIL=4
----------------------------------------
TOTAL: PASS=32 FAIL=13
RESULT: FAILED (2 suite(s) failed)
MUTATION b-crc-byte-order: DETECTED (run.sh exit=1，測試如預期失敗)
```

### (c) CRC 涵蓋範圍少 1 byte

```
========================================
MUTATION c-cover-minus-1-byte
----------------------------------------
== Building test_crc (cc -std=c99 -Wall -Wextra -Werror)
== Running test_crc
  PASS: GetDeviceInfo seq=0 CRC=82D4 (expected 82D4), covered=7, wire=9, order=high/low
  PASS: GetDeviceInfo seq=1 CRC=4285 (expected 4285), covered=7, wire=9, order=high/low
  PASS: ACK seq=0 CRC=6001 (expected 6001), covered=5, wire=7, order=high/low
PASS=7 FAIL=0
== Building test_roundtrip (cc -std=c99 -Wall -Wextra -Werror)
== Running test_roundtrip
  FAIL: roundtrip N=0 sub=0x00 (N=0, sub=00, seq=00, wire=7)
  FAIL: roundtrip N=1 sub=0x00 (N=1, sub=00, seq=00, wire=8)
  FAIL: roundtrip N=255 sub=0x00 (N=255, sub=00, seq=00, wire=262)
  FAIL: roundtrip N=0 sub=0xFF (N=0, sub=FF, seq=00, wire=7)
  FAIL: roundtrip N=1 sub=0xFF (N=1, sub=FF, seq=00, wire=8)
  FAIL: roundtrip N=255 sub=0xFF (N=255, sub=FF, seq=00, wire=262)
  FAIL: roundtrip N=3 sub=0xFF seq=0xFF (N=3, sub=FF, seq=FF, wire=10)
  FAIL: build GetDeviceInfo seq=0 == 00 02 00 40 00 02 01 82 D4
  FAIL: build GetDeviceInfo seq=1 == 00 02 00 40 01 02 01 42 85
PASS=0 FAIL=9
== Building test_errors (cc -std=c99 -Wall -Wextra -Werror)
== Running test_errors
PASS=19 FAIL=0
== Building test_ack (cc -std=c99 -Wall -Wextra -Werror)
== Running test_ack
  FAIL: build_ack seq=0 == 00 00 00 02 00 60 01
  FAIL: is_ack 辨識自己組的 ACK 並取回 seq=0xAB
  FAIL: is_ack 的 seq 指標可為 NULL
  FAIL: parse 接受 ACK 封包（N=0、flags=0x02、seq=0xAB）
PASS=6 FAIL=4
----------------------------------------
TOTAL: PASS=32 FAIL=13
RESULT: FAILED (2 suite(s) failed)
MUTATION c-cover-minus-1-byte: DETECTED (run.sh exit=1，測試如預期失敗)
========================================
MUTATION SUMMARY: detected=3 / 3
RESULT: ALL MUTANTS DETECTED
```

註：(b) 與 (c) 只改到送出路徑（`mb_put_crc`），`test_crc` 驗的是 `mb_crc16` 本身，所以仍全過；
失敗來自往返、完整 wire 向量與 ACK 測試——這正是這兩個變異該被抓住的地方。

---

## 未解問題

規格沒有講清楚、因此本函式庫**沒有**自行補上的部分：

1. **mb_parse 只接受 TX wire 格式（總長 N+7）。** §3.3 說 RX 讀到的是 N+8，多 1 byte 硬體狀態尾；
   規格沒有定義狀態尾要怎麼交給呼叫端，所以沒有做 RX 專用解析。要不要另開一個 RX 解析函式，待決定。
2. **RX CRC 由誰檢查。** §3.3 說原廠軟體不重算 RX CRC [O]，[I] 推論由 CS42L81 硬體檢查並反映在狀態尾，
   而狀態尾 bit1 的意義未知（原廠忽略）[I]。本函式庫一律驗 CRC，不區分 TX / RX。
3. **RX 的長度上限。** §3.3 說 RX 讀取時 `N+3 > 0x98` 視為錯誤（換算 N ≤ 0x95）。這是 RX 路徑的規則，
   `mb_build` / `mb_parse` 不強制，只提供常數 `MB_RX_MAX_PAYLOAD`。TX 是否也有同樣上限，規格未提。
4. **`mb_is_ack` 的判定寬嚴。** ACK 格式寫死 w[3] = 0x02，但 RX 分派規則是「r[3] 低 nibble == 2」。
   本實作採低 nibble 規則；若 r[3] bit7（要求 TX 序號歸零）同時為 1 還算不算 ACK，規格沒說。
5. **`mb_is_ack` 的回傳語義。** 工單只給簽名。本實作：1 = 是 ACK、0 = 不是（含 CRC 不符）、負值 = 參數錯誤。
   「形狀像 ACK 但 CRC 錯」是否該回負錯誤碼，沒有依據。
6. **w[1] 與 payload 首 byte 的關係。** §3.1 說 w[1]「原廠從 payload 第一 byte 複製；sub 0 / 0xFF 的
   payload 第一 byte 本身就是長度」。`mb_build` 依工單 API 由呼叫端直接給 n，不檢查 `payload[0] == n`；
   兩者是否恆等，規格沒有明講。
7. **w[0] 的檢查。** 工單只要求 `mb_parse` 驗 CRC 與長度，所以不檢查 w[0] 是否為 0；RX header r[0] 的語義規格未描述。
8. **`mb_build_ack` 的回傳值。** 工單未指定；本實作與 `mb_build` 一致回傳總長 7。
9. **序號管理不在本函式庫。** TX 序號的全域計數、r[3] bit7 觸發歸零、8 格環形 ACK 佇列都屬驅動層狀態，
   函式庫不保存任何狀態。
10. **向量來源。** §3.4 說明測試向量是由同一演算法算出，不是匯流排擷取；獨立錨點只有標準檢查值 0xBB3D。
    真正的線上驗證要等 NanoEmu 或真機。

---

## 限制遵守

- 只在 `src/watchos/mikeybus/` 下新增檔案，沒有修改任何既有檔案（包含規格文件）。
- 沒有 commit / push / 切分支 / stash（`nano7-watchos` 也不是 git 工作樹）。
- 沒有引入任何 Apple 二進位資料；CRC 用 bitwise 實作，不含原廠 256 項表。
