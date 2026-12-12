# 第三方原始碼

| 目錄 | 來源 | 版本 | 授權 | 用途 |
|---|---|---|---|---|
| `lz4/` | https://github.com/lz4/lz4 `lib/` | commit 見 `lz4/UPSTREAM_COMMIT` | BSD-2-Clause（`lz4/LICENSE`） | 壓縮比較；可進核心 |
| `minilzo/` | https://www.oberhumer.com/opensource/lzo/ minilzo-2.10 | 公開 repo 不附，要跑 `bench/` 的 LZO 比較時自行下載解壓到這裡 | GPL-2.0-or-later | **只作比較基準**，不進核心 |
| `wkdm/` | 本 repo `xnu/iokit/Kernel/WKdm*.{c,h}`（XNU 的 C 版 WKdm，Wilson/Kaplan 1997） | 同該樹 | 檔頭無授權字樣；隨 XNU 以 APSL-2.0 發布 | 壓縮比較；核心內已有同一份碼 |

minilzo 是 GPL：若將來真要採用 LZO，必須改用相容授權的實作或另議授權。
