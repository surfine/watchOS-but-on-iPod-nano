# `src/watchos/aap` — 可攜式 AirPods 控制協定（AAP）函式庫

純 C99、零動態配置（無 `malloc`/`free`）、無平台相依、無可變全域狀態的 Apple Accessory Protocol（AAP）與 BLE 鄰近配對廣播解析函式庫。

本函式庫為共用協定層，預定供以下兩個模組使用：
1. **watchOS 2.2.2（armv7k）AAP daemon**：在 Classic BT L2CAP PSM `0x1001` 上收發 AAP 封包，並解析 CoreBluetooth 掃描取得的 BLE 廣播。
2. **NanoEmu（QEMU）假 AirPods 模型**：驗證主機送出的 11-byte 控制命令、回應裝置資訊與金鑰、並加密產生 BLE 廣播。

---

## 檔案架構

- [`aap.h`](aap.h)：公開標頭（常數、錯誤碼、事件結構、編碼/解碼 API、BLE 解析與型號能力表）。
- [`aap.c`](aap.c)：AAP 封包編碼、L2CAP payload 解碼與 AirPods 型號能力表。
- [`aap_ble.c`](aap_ble.c)：Apple `4C 00 07 19` 鄰近配對 BLE 廣播解析、AES-128-ECB 1% 精確電量解密與 AAP 電量比對。
- [`aes128.h`](aes128.h) / [`aes128.c`](aes128.c)：無狀態 C99 AES-128-ECB 單區塊加/解密。
- [`NOTICE.md`](NOTICE.md)：第三方授權與來源出處（`n7airpods` MIT 全文與 LibrePods 僅讀文件聲明）。
- [`tests/`](tests/)：主機端單元測試與 [`tests/run.sh`](tests/run.sh) 執行腳本。

---

## API 總覽

### 1. 錯誤碼（`aap_err_t`）

| 錯誤碼 | 數值 | 意義 |
|---|---|---|
| `AAP_OK` | `0` | 成功 |
| `AAP_ERR_INVALID_ARG` | `-1` | NULL 指標或超出範圍的參數 |
| `AAP_ERR_BUF_TOO_SMALL` | `-2` | 呼叫端輸出緩衝區容量不足 |
| `AAP_ERR_TRUNCATED` | `-3` | 輸入封包長度不足 |
| `AAP_ERR_BAD_HEADER` | `-4` | 標頭不符（非 `04 00 04 00` 或不含 `4C 00 07 19`） |
| `AAP_ERR_MALFORMED` | `-5` | 結構錯誤、過長尾端位元組或非法欄位值 |
| `AAP_ERR_UNPAIRED` | `-6` | BLE 廣播為未配對模式（`paired == 0`） |
| `AAP_ERR_NOT_AIRPODS` | `-7` | BLE 型號 ID 不屬於 AirPods |
| `AAP_ERR_KEY_MISMATCH` | `-8` | AES-128-ECB 解密結果未通過合理性或與粗略 nibble 一致性檢查 |

### 2. 封包編碼（輸出至呼叫端緩衝區，回傳寫入 byte 數或負值錯誤碼）

| 函式 | 長度 | 說明 |
|---|---|---|
| `aap_encode_handshake(buf, cap)` | 16 | 連線後必送的交握幀（`00 00 04 00 01 00 02 00 ...`） |
| `aap_encode_subscribe(buf, cap)` | 10 | 訂閱通知（`0F 00 FF FF FF FF`） |
| `aap_encode_subscribe_mask(buf, cap, mask)` | 10 | 自訂 32-bit 遮罩訂閱通知 |
| `aap_encode_feature_enable(buf, cap, flags)` | 14 | 功能開關 `0x004D`（`AAP_FEATURES_DEFAULT = 0xD7`，舊版 `0xFF`） |
| `aap_encode_control(buf, cap, id, v1, v2, v3, v4)` | **11** | 固定 11 bytes 控制命令 `0x0009` |
| `aap_encode_listening_mode(buf, cap, mode)` | 11 | `0x0D` 聆聽模式（1 關 / 2 降噪 / 3 通透 / 4 自適應） |
| `aap_encode_listening_mode_configs(buf, cap, mask)` | 11 | `0x1A` 可循環模式遮罩（`0x01..0x0F`） |
| `aap_encode_one_bud_anc(buf, cap, enabled)` | 11 | `0x1B` 單耳降噪（`0x01` 開 / `0x02` 關） |
| `aap_encode_chime_volume(buf, cap, volume)` | 11 | `0x1F` 提示音量（`0..100`） |
| `aap_encode_ear_detection(buf, cap, enabled)` | 11 | `0x0A` 自動入耳偵測（`0x01` 開 / `0x02` 關） |
| `aap_encode_conv_awareness(buf, cap, enabled)` | 11 | `0x28` 對話感知（`0x01` 開 / `0x02` 關） |
| `aap_encode_auto_anc_strength(buf, cap, strength)` | 11 | `0x2E` AutoANC 強度（`0..100`） |
| `aap_encode_request_keys(buf, cap, key_type)` | 8 | `0x30` 要求鄰近金鑰（`AAP_KEY_TYPE_ENC = 0x04`、`AAP_KEY_TYPE_IRK = 0x01`） |

> **備註（`0x004D` 幀長）**：實機驗證（`n7airpods/integration/aap_transport.c` 與 `docs/PROTOCOL.md`）中 `0x004D` 為 14 bytes（`04 00 04 00 4D 00 [flags]` 後接 7 個 `00`）。規格摘要表曾漏列 1 個 `00`，本函式庫以實機 14 bytes 為準。

### 3. 封包解碼（`aap_decode(data, len, &ev)`）

傳入一個完整 L2CAP payload，輸出帶型別的 `aap_event_t`，絕不越界讀取：
- `AAP_EVENT_BATTERY`（`0x0004`）：最多 8 筆元件電量（左耳 `0x04`、右耳 `0x02`、充電盒 `0x08`、單機 `0x01`）與充放電/未連狀態。
- `AAP_EVENT_EAR_DETECTION`（`0x0006`）：主耳與副耳入耳狀態（`0` 入耳、`1` 離耳、`2` 在盒、`3` 斷線）。
- `AAP_EVENT_LISTENING_MODE`（`0x0009`, id `0x0D`）：目前聆聽模式（1..4）。
- `AAP_EVENT_CONV_AWARENESS`（`0x0009`, id `0x28`）：對話感知開關狀態。
- `AAP_EVENT_CONTROL`（`0x0009`, 其他 id）：一般控制通知（如 `0x16`、`0x1A`、`0x1B` 等）。
- `AAP_EVENT_CONV_AWARENESS_SPEAKING`（`0x004B`）：對話感知說話事件（`0x01`/`0x02` 降音量、`0x03` 還原）。
- `AAP_EVENT_DEVICE_INFO`（`0x001D`）：名稱（支援 UTF-8）、A 型號編號、製造商、序號、韌體版本與選用之左右耳序號。
- `AAP_EVENT_PROXIMITY_KEYS`（`0x0031`）：解析 `ENC_KEY`（type `0x04`, 16 bytes）與 `IRK`（type `0x01`, 16 bytes）。
- 主機端命令往返支援：`AAP_EVENT_HANDSHAKE`（`0x0001`）、`AAP_EVENT_SUBSCRIBE`（`0x000F`）、`AAP_EVENT_FEATURES`（`0x004D`）、`AAP_EVENT_KEY_REQUEST`（`0x0030`）。
- `AAP_EVENT_UNKNOWN`：其餘未知或可忽略 opcode（如 `0x000C`、`0x000E`、`0x002E`），提供指向輸入緩衝區的 `payload` 與 `payload_len`。

### 4. BLE 鄰近配對廣播解析（`aap_ble_parse_adv`）

- 可傳入純 Apple 製造商資料（`4C 00 07 19 ...`，29 bytes）或完整 BLE AD payload（函式會自動搜尋 `4C 00 07 19` 簽章）。
- 未提供 `enc_key`（傳 `NULL`）時，解出型號 ID、左右耳與充電盒 10% 粗略電量（`0xF` 轉為 `-1`）、充電位元、開蓋狀態、入耳與在盒旗標；可搭配 `aap_ble_match_aap_battery()` 與 AAP 電量交叉比對確認是否為自己的耳機。
- 提供 16-byte `enc_key` 時，以 `aes128_decrypt_block()` 解密尾端 16 bytes，驗證數值範圍與 10% nibble 一致性後輸出 1% 精確電量與充電位元，並標記 `AAP_BLE_FLAG_EXACT | AAP_BLE_FLAG_VERIFIED`。

### 5. 型號能力表（`aap_model_find`）

依序以 **BLE 型號 ID → A 編號 → 名稱關鍵字 → 保守預設（僅基本電量與入耳）** 查詢，涵蓋 AirPods 1/2/3/4/4 ANC、AirPods Pro 1/2/2 USB-C/3、AirPods Max（Lightning/USB-C）。搭配 `aap_model_supports_mode()` 與 `aap_model_allowed_mode_mask()` 供 UI 決定顯示哪些模式按鈕。

---

## 編譯與測試

### 主機端執行全部測試（macOS Apple clang）

```sh
./src/watchos/aap/tests/run.sh
```

腳本使用 `-std=c99 -Wall -Wextra -Werror -O2` 編譯並執行全部三個測試組（AES-128、AAP 編解碼與型號表、BLE 廣播與實機向量），輸出每組與總計 PASS/FAIL 統計。

### 納入其他目標專案（如 watchOS armv7k 或 NanoEmu）

僅需編譯以下三個 `.c` 檔並將 `src/watchos/aap` 加入 include 路徑：
- `src/watchos/aap/aap.c`
- `src/watchos/aap/aap_ble.c`
- `src/watchos/aap/aes128.c`

---

## 出處與授權

本函式庫參考並部分改寫自 [danfragoso/n7airpods](https://github.com/danfragoso/n7airpods)（MIT License，© 2026 Danilo Fragoso），協定語意參考自公開協定文件。完整第三方聲明與 MIT 授權全文請見 [`NOTICE.md`](NOTICE.md)。
