# Notices & Third-Party Attributions

本目錄（`src/watchos/aap/`）包含可攜式 C99 Apple Accessory Protocol（AAP）與 BLE 鄰近配對廣播解析函式庫。

## 1. n7airpods（MIT License）

本函式庫的以下部分參考或改寫自 [danfragoso/n7airpods](https://github.com/danfragoso/n7airpods)（僅取用其 MIT 授權之程式碼與測試向量，未取用任何非 MIT 美術資產、Pixo 韌體位址或 NanoApps 整合碼）：

- `aes128.h` / `aes128.c`：改寫自 `integration/aes128.h` 與 `integration/aes128.c`（改為唯讀常數表、加入 `aes128_encrypt_block` 並強化堆疊抹除）。
- `aap_ble.c`：改寫自 `integration/aap_le.c` 之 Apple `4C 00 07 19` 廣播欄位解析、AES-128-ECB 解密一致性驗證與 AAP 電量交叉比對邏輯。
- `aap.c`：封包格式常數、解碼結構與型號能力表參考自 `integration/aap_transport.c`、`app/aap_ctl/aap_models.c` 與 `docs/PROTOCOL.md`。
- `tests/fixtures/real_adverts.inc`：直接沿用自 `tools/fixtures/real_adverts.inc` 的 5 筆實機 AirPods Pro 2（USB-C）BLE 廣播向量。
- `tests/test_aes128.c` 與 `tests/test_aap_ble.c`：包含改寫自 `tools/test_aes128.c`、`tools/test_aap_le.c` 與 `tools/host_shim/test_enc.c` 的測試向量。

`n7airpods` 原文授權如下：

```text
MIT License

Copyright (c) 2026 Danilo Fragoso

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## 2. LibrePods（GPL-3.0，未複製任何程式碼）

- 來源：[kavishdevar/librepods](https://github.com/kavishdevar/librepods)（GPL-3.0）。
- 使用方式：**未複製任何原始碼**。本函式庫所依據的線性協定事實（opcode、封包框長、欄位語意與型號編號）皆透過公開文件與 `n7airpods/docs/PROTOCOL.md` 轉述之協定規格獨立實作。

## 3. 非 MIT 資產排除與商標聲明

- 本目錄**不包含** `n7airpods` 中任何 Apple 產品衍生美術圖（如 `aap_art.c`、`icon_art.png`），亦**不包含**任何 Apple 二進位資料或韌體片段。
- Apple、AirPods、AirPods Pro、AirPods Max、watchOS、iPod nano 為 Apple Inc. 之註冊商標，此處僅用於說明相容裝置型號。
