# Implementation Plan：可攜式 AirPods 控制協定（AAP）函式庫（WO-A4）

## 1. 目標與設計原則

在 `src/watchos/aap/` 建置一套純 C99、無動態配置、無平台相依的 AAP 協定與 BLE 廣播解析函式庫，供兩處共用：
1. watchOS 2.2.2 上的 AAP daemon（armv7k）。
2. NanoEmu（QEMU）中的假 AirPods 模型。

核心約束：
- 純 C99（`-std=c99 -Wall -Wextra -Werror`），不使用 GNU 專屬語法、不依賴 64-bit `long`、不進行未對齊指標轉型。
- 零動態記憶體配置（不呼叫 `malloc`/`free`），所有輸出皆寫入呼叫端提供的緩衝區或結構。
- 無全域可變狀態（`aes128.c` 使用唯讀 `const` S-box / InvS-box 查表，天然支援多執行緒與可重入）。
- 不引入任何 Apple 二進位資料或美術圖，不引入 GPL-3.0 程式碼，保留引用自 `n7airpods`（MIT，© 2026 Danilo Fragoso）的授權與著作權宣告。

## 2. 檔案清單

| 檔案路徑 | 說明 |
|---|---|
| `src/watchos/aap/PLAN.md` | 本實作計畫 |
| `src/watchos/aap/TASKS.md` | 任務追蹤清單 |
| `src/watchos/aap/WALKTHROUGH.md` | 交付說明、完整測試輸出、變異測試紀錄、未覆蓋 opcode |
| `src/watchos/aap/aap.h` | 公開標頭：常數、錯誤碼、事件型別、編碼/解碼 API、BLE 廣播結構、型號能力表 API |
| `src/watchos/aap/aap.c` | AAP 封包編碼器、L2CAP payload 解碼器、型號能力表查詢 |
| `src/watchos/aap/aap_ble.c` | Apple proximity pairing 廣播（`4C 00 07 19`）解析、AES-128-ECB 1% 精確電量解密、AAP 電量交叉比對 |
| `src/watchos/aap/aes128.h` | AES-128 單區塊加/解密介面 |
| `src/watchos/aap/aes128.c` | 純 C99 無狀態 AES-128-ECB 單區塊解密與加密（供 BLE 解密與測試/模擬器加密） |
| `src/watchos/aap/NOTICE.md` | 第三方授權與來源出處（n7airpods MIT 全文、LibrePods 僅讀文件聲明、商標聲明） |
| `src/watchos/aap/README.md` | 繁體中文 API 說明、編譯方式與來源出處 |
| `src/watchos/aap/tests/fixtures/real_adverts.inc` | 取自 n7airpods（MIT）的 5 筆實機 AirPods Pro 2 USB-C 廣播向量 |
| `src/watchos/aap/tests/test_aes128.c` | FIPS-197 C.1 與 NIST SP 800-38A F.1.2 加/解密測試 |
| `src/watchos/aap/tests/test_aap.c` | 全部編碼命令位元組比對、每種事件解碼、截斷/過長/壞標頭/無效參數、型號能力表測試 |
| `src/watchos/aap/tests/test_aap_ble.c` | `real_adverts.inc` 全部 5 筆實機廣播、加密 1% 解密（左耳主/右耳主/電量未知）、金鑰不符、AAP 電量比對、截斷與非 AirPods 廣播測試 |
| `src/watchos/aap/tests/run.sh` | 一行指令以 `-std=c99 -Wall -Wextra -Werror` 編譯並執行全部測試，輸出 PASS/FAIL 統計 |

## 3. 協定細節確認與設計備註

- **功能開關（opcode `0x004D`）長度**：`n7airpods/docs/PROTOCOL.md`（line 94）與實機驗證過的 `n7airpods/integration/aap_transport.c`（line 237）皆為 **14 bytes**（`04 00 04 00 4D 00 [flags] 00 00 00 00 00 00 00`，亦即 opcode 後接 8 bytes payload）。整理文件 `airpods-a2dp-aap.md` §4 表格少寫了一個 `00`。本函式庫採實機驗證的 **14 bytes**（`AAP_FEATURES_LEN = 14`），預設旗標提供 `AAP_FEATURES_DEFAULT = 0xD7` 與 `AAP_FEATURES_LEGACY = 0xFF`。
- **控制命令（opcode `0x0009`）**：嚴格固定 **11 bytes**（`AAP_CONTROL_LEN = 11`），編碼輸出與解碼檢驗皆強制 11 bytes。
- **雙向支援**：`aap_decode()` 除了裝置→主機事件（`0x0004` 電量、`0x0006` 入耳、`0x0009` 聆聽模式/對話感知/一般控制、`0x001D` 裝置資訊、`0x0031` 金鑰、`0x004B` 對話感知說話事件）與未知 opcode（`AAP_EVENT_UNKNOWN`）外，也支援解碼主機→裝置幀（`0x0001` Handshake、`0x000F` 訂閱、`0x004D` 功能開關、`0x0030` 要求金鑰），方便 NanoEmu 假 AirPods 模型直接復用。

## 4. 公開 API 規劃

### 4.1 錯誤碼（`aap_err_t`）
- `AAP_OK = 0`
- `AAP_ERR_INVALID_ARG = -1`
- `AAP_ERR_BUF_TOO_SMALL = -2`
- `AAP_ERR_TRUNCATED = -3`
- `AAP_ERR_BAD_HEADER = -4`
- `AAP_ERR_MALFORMED = -5`
- `AAP_ERR_UNPAIRED = -6`
- `AAP_ERR_NOT_AIRPODS = -7`
- `AAP_ERR_KEY_MISMATCH = -8`

### 4.2 編碼器（回傳寫入 byte 數，錯誤回負值 `aap_err_t`）
- `int aap_encode_handshake(uint8_t *buf, size_t cap);`（16 bytes）
- `int aap_encode_subscribe(uint8_t *buf, size_t cap);`（10 bytes，`FF FF FF FF`）
- `int aap_encode_subscribe_mask(uint8_t *buf, size_t cap, uint32_t mask);`（10 bytes）
- `int aap_encode_feature_enable(uint8_t *buf, size_t cap, uint8_t flags);`（14 bytes）
- `int aap_encode_control(uint8_t *buf, size_t cap, uint8_t id, uint8_t v1, uint8_t v2, uint8_t v3, uint8_t v4);`（固定 11 bytes）
- `int aap_encode_listening_mode(uint8_t *buf, size_t cap, aap_listening_mode_t mode);`（`0x0D`）
- `int aap_encode_listening_mode_configs(uint8_t *buf, size_t cap, uint8_t mask);`（`0x1A`）
- `int aap_encode_one_bud_anc(uint8_t *buf, size_t cap, bool enabled);`（`0x1B`）
- `int aap_encode_chime_volume(uint8_t *buf, size_t cap, uint8_t volume);`（`0x1F`，0..100）
- `int aap_encode_ear_detection(uint8_t *buf, size_t cap, bool enabled);`（`0x0A`）
- `int aap_encode_conv_awareness(uint8_t *buf, size_t cap, bool enabled);`（`0x28`）
- `int aap_encode_auto_anc_strength(uint8_t *buf, size_t cap, uint8_t strength);`（`0x2E`，0..100）
- `int aap_encode_request_keys(uint8_t *buf, size_t cap, uint8_t key_type);`（`0x30`，8 bytes）

### 4.3 解碼器（回傳 `AAP_OK` 或負值 `aap_err_t`）
- `int aap_decode(const uint8_t *data, size_t len, aap_event_t *out);`
  - 支援事件：`AAP_EVENT_BATTERY`、`AAP_EVENT_EAR_DETECTION`、`AAP_EVENT_LISTENING_MODE`、`AAP_EVENT_CONV_AWARENESS`、`AAP_EVENT_CONV_AWARENESS_SPEAKING`、`AAP_EVENT_CONTROL`、`AAP_EVENT_DEVICE_INFO`、`AAP_EVENT_PROXIMITY_KEYS`、`AAP_EVENT_HANDSHAKE`、`AAP_EVENT_SUBSCRIBE`、`AAP_EVENT_FEATURES`、`AAP_EVENT_KEY_REQUEST`、`AAP_EVENT_UNKNOWN`。

### 4.4 BLE 廣播解析
- `bool aap_ble_is_airpods_model(uint16_t model_id);`
- `int aap_ble_parse_adv(const uint8_t *data, size_t len, const uint8_t enc_key[16], aap_ble_adv_t *out);`
- `bool aap_ble_match_aap_battery(const aap_ble_adv_t *adv, int8_t aap_left, int8_t aap_right);`

### 4.5 型號能力表
- `const aap_model_info_t *aap_model_find(uint16_t ble_id, const char *model_number, const char *name);`
- `bool aap_model_supports_mode(const aap_model_info_t *model, aap_listening_mode_t mode);`
- `uint8_t aap_model_allowed_mode_mask(const aap_model_info_t *model);`

## 5. 測試清單

1. **AES-128 (`test_aes128.c`)**
   - FIPS-197 Appendix C.1 加密與解密向量
   - NIST SP 800-38A F.1.2 加密與解密向量
   - `n7airpods` `TEST_ENC` 向量解密驗證（驗證明文與 `test_aap_le.c` 規格一致）
   - 原地（in-place：`in == out`）加/解密安全性
2. **AAP 編解碼與型號表 (`test_aap.c`)**
   - 所有編碼函式逐 byte 核對規格向量，包含緩衝區過小、NULL 指標、非法參數（無效模式、音量 >100、遮罩為 0 或 >0x0F 等）
   - 嚴格確認所有 `0x0009` 控制命令剛好 11 bytes
   - 每種事件解碼：電量（多筆/單筆/斷線狀態/未知電量）、入耳狀態（入耳/離耳/在盒/斷線）、聆聽模式（4 種模式）、對話感知開關（開/關）、對話感知說話事件（01/02/03）、一般控制通知（`0x16`、`0x1A` 等）、裝置資訊（標準 5 欄位、位移起始、含 UTF-8 名稱、左/右耳序號）、金鑰（僅 ENC_KEY、ENC_KEY + IRK）、主機端幀往返（Handshake/Subscribe/Features/KeyRequest）、未知 opcode（`0x000C`、`0x000E`、`0x002E`、`0x1234`）
   - 邊界與負面測試：空緩衝區、長度 0..5 截斷、錯誤標頭、每種 opcode 的截斷與過長輸入、`0x0031` 內嵌錯誤 key 長度與整數溢位防禦、`0x0004` 筆數過大或截斷、`len > AAP_MAX_PACKET_LEN`
   - 型號能力表：依 BLE ID、A 編號、名稱（大小寫不敏感）與未知回退查詢，驗證 ANC / Adaptive / Single battery / 模式遮罩
3. **BLE 廣播解析 (`test_aap_ble.c`)**
   - 全部 5 筆 `n7airpods` `real_adverts.inc` 實機廣播（包含左耳為主與右耳為主交換、充電旗標、開蓋/關蓋、入耳、盒電量未知 `0xF`）
   - 包在完整 BLE AD 結構（前綴 `1E FF`）內的掃描定位
   - `n7airpods` 加密測試向量（`TEST_ENC`）1% 精確解密與 `EXACT|VERIFIED` 旗標
   - 自製加密測試向量：右耳為主對調、盒電量未知 `0x7F`、充電位元 bit7 解出
   - 錯誤金鑰解密失敗（`AAP_ERR_KEY_MISMATCH`）
   - AAP 電量交叉比對（差值 <=15 通過、>15 拒絕）
   - 負面測試：非 `4C 00 07 19` 標頭、`paired == 0`、非 AirPods 型號、截斷長度（4/12/28 bytes）
4. **變異測試（Mutation Check）**
   - 故意修改一處實作（例如修改控制命令編碼的一個 byte 或 BLE nibble 偏移），執行 `run.sh` 確認測試確實失敗，記錄輸出後還原並重跑確認全數通過。
