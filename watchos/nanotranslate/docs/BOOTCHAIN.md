# NT-wo-bootchain：iPod nano 6（S5L8723 / N20）開機鏈調查

調查日期：2026-12-12。範圍：只讀調查，回答「能不能把自編的 ARMv6 XNU 載進 nano 6 的 RAM 並執行、印出第一行 log」。
作者：nt-bootchain session（Opus，受 local_1339f404 委派）。

**一句話結論：有已知且已在 macOS 上可用的程式碼執行途徑（S5Late-8723），而且整條鏈大多有對口的前人成果可抄、不用重造輪子——漏洞用 NyanSatan/S5Late-8723，低階驅動抄 freemyipod 的 N72（S5L8720，與 8723 同族）u-boot/linux，XNU 板級骨架與免焊線 log 抄本專案已在實體 nano 7 開機成功的 `pe_s5l8740_n31.c`。把自編映像載入 RAM 並跳轉可行，且不需要焊線序列埠就能印第一行 log。真正要自己做、也就是卡點的，只有三處：(1) 把 S5L8720 驅動值填進 nano 7 的 XNU 骨架並處理 ARM1176/A5 差異；(2) boot_args 對齊本專案 XNU；(3) 核心接管 USB 後第一行 log 的回讀管道（外加：手邊沒接實體 nano 6）。最省力、現在就能做的開局是先在 QEMU（RealView-EB + arm1176）把 ARM_RVEB_V6 核心印出第一行，再碰硬體。**

來源標記：`[已確認]`＝有程式碼/官方文件直接佐證；`[推論]`＝由同族或設計文件合理推斷、未獨立核實；`[未確認]`＝查不到公開佐證。

寫法原則（依使用者 `[[feedback-copy-prior-art]]`）：每一步**先寫前人已有什麼、可直接拿來用的是什麼**，只有找不到現成做法的地方才列為「要自己做」；若現成做法明顯不如我們能做的，提出自己做並附比較依據。

### 前人成果總表（可直接移植到 nano 6 的排在前面）

| 來源 | 它是什麼 | 對 nano 6 的可用度 |
|---|---|---|
| **freemyipod N72 u-boot / linux** | **iPod touch 2G = S5L8720、ARM1176+VFP** 的完整 bare-metal→Linux 開機鏈（SDRAM init、UART、VIC、timer、clock、NAND） | **最對口**：S5L8723 是 S5L8720 的 die-shrink，同 CPU 同 SoC 族。這是 SDRAM 初始化與各週邊驅動的首選抄襲來源。`[推論，待逐檔核]` |
| **NyanSatan/S5Late-8723** | nano 6 的 bootrom 漏洞實作（在本 Mac 現成可用） | **直接用**，不用自己寫漏洞。`[已確認]` |
| **本專案 `pe_s5l8740_n31.c`** | 已在實體 nano 7 開機成功的 XNU 板級層＋免焊線 log（NLOG ring＋USB EP0） | XNU 板級層與「第一行 log 不靠 UART」的做法模板。`[已確認]` |
| **本專案 `NT-wo-kernel`** | 已連結成功的 ARMv6 `mach_kernel`＋ARM1176 CP15/cache patch | 要跑的核心本體與 ARM1176 相容層。`[已確認]` |
| n72-gles / n72-string | S5L8720 的 MBX Lite GLES1.1、ARMv6 字串函式 | 圖形（後期）、memset/memcmp 熱點。`[已確認]` |
| darwin-on-arm `pe_s5l8720x.c` | winocm 的 S5L8720X 板級層 | **全是空 stub，不能抄**，只當暫存器命名參考。`[已確認]` |

---

## 1. nano 6 有沒有公開的程式碼執行途徑？

**有，而且不只一個。** `[已確認]`

### 1.1 S5Late（bootrom/DFU 漏洞）

- **漏洞本體**：DFU `DNLOAD` 處理只檢查單次傳輸的 `wLength`，不檢查累計寫入量。連續多次 download 可溢位緩衝區，蓋掉 SRAM 尾端的 `g_State` 指標（`0x2202fff4`），進而完全接管 bootrom 的狀態結構。
  - 來源：`NanoTranslate/prior-art/wInd3x/pkg/exploit/s5late_n7g.go:5-30`（註解完整描述）；[freemyipod S5Late 頁](https://freemyipod.org/wiki/S5Late)；[The Apple Wiki S5Late](https://theapplewiki.com/wiki/S5Late)。
- **揭露**：2024-12-16，發現者 gsch（`__gsch`）。`[已確認，The Apple Wiki]`
- **nano 6 專用移植**：gsch 原版（[m-gsch/S5Late](https://github.com/m-gsch/S5Late)）只支援 nano 7G；**nano 6G 用 NyanSatan 的 [S5Late-8723](https://github.com/NyanSatan/S5Late-8723)**（S5L8723 = nano 6、S5L8443 = shuffle 4、S5L8740 = nano 7 都支援）。`[已確認]`
- **能做什麼**（S5Late-8723 README + 原始碼 `S5Late` 主程式，逐一對照 CLI verb）：`[已確認]`
  - `dump`：讀任意記憶體（ROM、SRAM）。
  - `image1`：用機內 GID 金鑰解密 Image1 包裝的韌體。
  - `aes`：用 GID/UID 金鑰做任意 AES 加解密。
  - `call`：呼叫 ROM 內任意函式（最多 8 個參數），回傳值。
  - `rd32` / `wr32`：讀寫任意 32-bit 記憶體（`read32`/`write32`）。
  - `boot`：載入並啟動自製 2nd-stage 映像（WTF/Image1）。
- **在哪跑**：純 Python + pyusb，作者在 **M4 Max MacBook Pro 與 12 吋 MacBook 上實測過**，且「不用任何特殊 USB haxx，應該到哪都能跑」。→ **可直接在一般 Mac 上執行，不需要 Linux/樹莓派**（這點和舊版 wInd3x 對 nano 4G/5G 的「只能 Linux」限制不同）。`[已確認，README]`
- **進 DFU（nano 6）**：同時按住**音量－＋電源**，直到出現 Apple 標誌，繼續按住到螢幕變黑再 1–2 秒。USB 會列舉成 `USB DFU Device`，PID `0x1232`，序號 `87230000000001`。`[已確認，README]`

### 1.2 ipod_sun（使用者空間漏洞）

- CUB3D 的 `ipod_sun`（Malformed CFF Vulnerability）是 **RetailOS 使用者空間**的漏洞鏈，被用來在 S5Late 開發期從「正在跑的 RetailOS」把 bootrom 的 `g_State` 結構 dump 出來（因為 RetailOS 開機後還沒把它清零）。`[已確認，S5Late-8723 README credits；s5late_n7g.go:20-22]`
- 對我們的用途次要：它是取得 `g_State` 樣本的手段，不是載入自製核心的主路徑。

### 1.3 wInd3x 的整合狀態（來源互相矛盾，需留意）

- 本機複本 `wInd3x`（commit `3c0f2a6f36424cfa9d6ba5826e9461c45bd551f9`）README 把 Nano 6G 標成：Haxed DFU **YES**、Decrypt/Dump **YES**、CFW **YES**、Exploit `s5late -> wInd3x`、備註 **Experimental**。`wInd3x` 的 README「Nano 6G and 7G」小節卻又寫「漏洞在這些裝置上似乎不存在」——那段指的是 **wInd3x 自己的 SETUP-packet 漏洞**，不是 s5late；nano 6/7 走的是 s5late 再橋接到 wInd3x 的程式碼庫。`[已確認，README 兩段並讀]`
- [freemyipod 主頁](https://freemyipod.org/)（搜尋結果，未逐字抓頁）把 Nano 6G 列入「wInd3x 允許 **untethered 且安全**的程式碼執行」並列出「Patched retailOS」。這和 bootrom 漏洞本質是 tethered 有出入（見 §2）。`[未確認：untethered 的確切含意，可能指刷了 patched retailOS 之後的持久路徑，需另查]`

---

## 2. 能不能載入任意映像到 RAM 並跳轉？上限？是否 tethered？

### 2.1 可以跳轉——有兩層原語 `[已確認]`

1. **低階**：pwnDFU 模式下有 `wr32`（任意位址寫 4 bytes）＋ `call`（跳到任意位址，帶參數）。理論上可以把任意 payload 一字一字寫進任何可寫記憶體再跳過去。缺點：`wr32` 每次 USB 交易只搬 4 bytes，搬 MB 級核心會非常慢。
   - 來源：`S5Late` 主程式 `do_write` / `do_call` / `write32`。
2. **高階（實用路徑）**：`boot <file>` 用標準 DFU download（每包最大 `0x800` bytes）把一個 **Image1/WTF 2nd-stage** 送進去，再觸發 manifest，由 bootrom 複製映像、跳到 `Image1.entrypoint`。
   - 來源：`S5Late` 的 `do_boot` 與 `Image1` 類別（`entrypoint`、`bodylen` 欄位；8723 的 header `dataoff = 0x400`）。

### 2.2 位址與大小 `[部分已確認 / 部分推論]`

- **bootrom**：`0x20000000`（開機時也鏡射到 `0x0`）。SRAM：`0x22000000`，容量約 **192 KB**（README `dump 0x22000000 0x30000`）。`[已確認]`
- **SDRAM**：Samsung K4X51323PI Mobile DDR，**64 MB**，PoP 疊封。基底位址 **`0x08000000`**。`[推論]`——依據：本專案 DESIGN §8 記的 framebuffer `0x089c0000`、nano 7 NLOG 緩衝 `0x0bf00000`（都落在 `0x08000000`–`0x0c000000`），以及 S5L87xx 一貫的記憶體圖；S5L8723 晶片頁本身是 stub，沒有公開 memory map 可直接核實。
- **核心要放哪**：SRAM 只有 192 KB，放不下 XNU。自編核心必須落在 SDRAM（`0x08xxxxxx`）。
- **大小上限**：漏洞本身不是瓶頸。`boot` 走 `0x800`/包可以送任意大小，但 **bootrom DFU 是把 2nd-stage 載進 SRAM 執行**；要把 MB 級 XNU 放進 SDRAM，需要一個小的 2nd-stage loader 負責（確保）SDRAM 初始化、把核心搬到 `0x08000000`、設好 boot_args 再跳。所以「上限」實務上＝ SDRAM 的 64 MB 減去 loader 與 boot_args 的佔用。`[推論]`

### 2.3 Tethered？**是。** `[已確認]`

- S5Late 是 bootrom 漏洞，不改任何持久狀態，**每次開機都要用 USB 從 Mac 重跑一次**（freemyipod S5Late 頁標題即「Tethered iPod bootrom/DFU exploit」）。對「印出第一行 log」的里程碑，tethered 完全夠用，而且反而方便（Mac 一直接著）。
- freemyipod 主頁提到的「untethered」應是指另外刷 patched RetailOS / CFW 的持久路徑，與本任務無關，且未獨立核實。`[未確認]`

---

## 3. 開機後要碰的硬體：公開掌握到什麼程度

### 3.1 CPU／ISA `[已確認]`

- ARM1176JZF-S，ARMv6（KZ）＋ VFPv2（只有 d0–d15，沒有 d16–d31），單核。S5L8723 被 The Apple Wiki 判定為 **S5L8720 的 die-shrink**（[S5L8723 頁](https://theapplewiki.com/wiki/S5L8723)）——意味 **S5L8720 的驅動與暫存器圖可直接沿用**。
- 本專案已處理的 ARM1176 相關：CP15 整顆 cache invalidate、erratum 411920、SCTLR.U＝1 非對齊存取、TPIDRURW 保存（見 `NT-wo-kernel/NOTES.md`、DESIGN §7、記憶體 `[[armv6-thumb2-silent-misdecode]]`、`[[nano6-vs-nano7-cpu]]`）。

### 3.2 各週邊：XNU ARMv6 開到 serial console 需要哪些、哪些可抄

**前人優先**：驅動的首選來源不是從頭寫，而是 **freemyipod 的 N72（iPod touch 2G = S5L8720）u-boot/linux**——同為 ARM1176、S5L8720 族，S5L8723 只是 die-shrink，SDRAM init、UART、VIC、timer、clock、NAND 都能從 N72 的 S5L8720 板級碼移植。本機 `prior-art/` 目前只有 n72-gles/n72-string（S5L8720 的 GLES 與字串函式），u-boot/linux 只在 `SOURCES.md` 記了提交號（未複製），需要時從 freemyipod fork 取。`[推論，待逐檔核]`

XNU 這一側，本專案**已有一個真的在實體 nano 7G 上開機成功的板級層**：`NT-wo-kernel/xnu/pexpert/arm/pe_s5l8740_n31.c`（S5L8740 / N31，Cortex-A5 / ARMv7），是 XNU 板級層的結構模板（把 N72 的 S5L8720 暫存器值填進這個 XNU 骨架）。對應 nano 6 的工單是 **WO-K1（S5L8723 板級層）、WO-K2、WO-K3、WO-K4**（DESIGN §7）。

| 項目 | XNU 開第一行 log 需要什麼 | 公開/本機可抄的來源 | 狀態 |
|---|---|---|---|
| **時脈（PMGR/clock gate）** | 確保 UART/timer 時脈開啟（通常 bootrom/2nd-stage 已開） | **首選 N72 u-boot 的 S5L8720 clock 碼**；對照 pe_s5l8740_n31.c `N31_CLKCON_PHYS 0x3c500000`、iPodLinux/Rockbox S5L8700 | `[推論]` S5L8723 位址未核 |
| **中斷控制器** | XNU `interrupt_init`：PL192 VIC（ARM PrimeCell）；開 timer IRQ、設 vector | **首選 N72 linux 的 S5L8720 VIC 驅動**；對照 pe_s5l8740_n31.c VIC0 `0x38e00000`/VIC1 `0x38e01000`、PL192 偏移（`:26-56`）；darwin-on-arm 註解說 8720「有 4 顆 PL192」 | `[推論]` 8723 用幾顆 VIC/基底未核 |
| **計時器（timebase）** | XNU `timebase_init`/`get_timebase`：讀 64-bit counter | **首選 N72 的 S5L8720 timer 驅動**；對照 pe_s5l8740_n31.c timer `0x3c700000`、通道 B→IRQ 8、64-bit counter `0x80/0x84`（`:29,56-67,370-392`） | `[推論]` 8723 位址/IRQ 未核 |
| **UART（若走實體序列）** | `uart_init`/`putc`/`getc`：Samsung S3C 式 UART（`UTXH 0x20`、`URXH 0x24`、`UFSTAT 0x18`、`UTRSTAT 0x10`） | **首選 N72 的 S5L8720 UART 驅動（含實體埠初始化）**；對照 pe_s5l8740_n31.c `n31_uart_tx_raw`（`:70-73,120-168`，nano 7 用 UART3 `0x3dd00000`） | 見 §3.3 |
| **SDRAM 初始化** | 2nd-stage 若需自初 DDR | **首選 N72 u-boot 的 S5L8720 DRAM init（K4X51 系列 Mobile DDR）** | `[推論]` 8723 時序參數未核 |
| **framebuffer** | 第一行 log 不需要；可當輸出 | 本專案筆記：nano 6 240×240 RGB565，fb `0x089c0000`（DESIGN §8）；N72 linux 的 S5L8720 LCD 驅動 | `[已確認（本專案筆記）]` |
| **NAND** | **第一行 log 不需要**（核心可純從 RAM 跑） | 持久開機才需要：**首選 N72 linux 的 S5L8720 NAND/FTL**；wInd3x 的 8723 `NANDInit/NANDRead` **未實作**（s5late_n7g.go 全 `unimplemented`）。晶片 Toshiba TH58NVG6E2FLA4C MLC 8GB（[freemyipod Nano 6G](https://freemyipod.org/wiki/Nano_6G)） | 工作量 L |

> 注意：本機 `prior-art/darwin-on-arm-xnu/pexpert/arm/pe_s5l8720x.c` 雖然名字對（S5L8720X），但 `putc`/`getc`/`uart_init`/`interrupt_init`/`timer_value` **全是空 stub（直接 return）**，winocm 從沒真的實作。**不能照抄，只能當暫存器命名參考。** `[已確認]`

### 3.3 nano 6 有沒有可用的 serial？——關鍵結論

- **SoC 內有 UART，且 RetailOS 用得到**：RetailOS 的 6G 韌體（1.0–1.2）有開機選項 `tpodlogprint_to_uart`（[RetailOS Options](https://freemyipod.org/wiki/RetailOS_Options)，搜尋結果）。→ UART 控制器存在、firmware 可以往它印。`[已確認該選項存在]`
- **但是**：6G **沒有** `uart30pin_debug` 選項，而且公開資料**查不到** nano 6 的外部 UART 測試點 / 30-pin 除錯線定義（freemyipod 檔案伺服器那份 UART 報告是第一代 mini/nano 的 PP5022，不適用）。→ **「焊一條線把第一行 log 印到實體序列埠」在 nano 6 上不是可靠路徑。** `[未確認：外部 UART pad 位置]`
- **本專案已經在實體 nano 7G 上繞過了「沒有序列線」這件事，做法可直接搬到 nano 6**：`[已確認，pe_s5l8740_n31.c]`
  1. **SDRAM log ring「NLOG」**：magic `'NLOG'`（`0x474f4c4e`）放在實體 `0x0bf00000`、大小 `0x40000`（`:39-41`）。核心把 log 寫進這塊 SDRAM。
  2. **USB EP0 控制管道**：host→guest 用 USB EP0 vendor request `0xE3`（`:255-258`），log 經 EP0 dump 回 host。
  - n31 的註解明說：`real physical Nano 7G (no wired UART cable)`（`:122-124`）——它本來就不靠焊線 UART。
- **對 nano 6 的含意**：把第一行 log 寫進固定 SDRAM 位址即可；回讀有兩條路：(a) 核心 panic/reboot 回 S5Late pwnDFU，再用 `dump` 讀那塊 SDRAM（**前提：warm reset 後 DDR 內容還在——未確認**）；或 (b) 核心自己實作一個最小 USB EP0 回應器（和 n31 一樣）。這就是 §4 的主要卡點。

---

## 4. 從現在到「自編 ARMv6 XNU 在實體 nano 6 印出第一行 log」

前置條件現況：`system_profiler SPUSBDataType` 現在**沒有**接到任何 iPod（本次已查，0 筆）。步驟 1 之後都需要一台實體 nano 6。

每步分兩欄：**前人已有／可直接用**（先）與**要自己做**（只列找不到現成做法、或現成明顯不夠的部分，附理由）。量＝自己做的部分的工作量。

| # | 步驟 | 前人已有／可直接用 | 要自己做（＋為何現成不夠） | 量 |
|---|---|---|---|---|
| 0 | **先在 QEMU 開第一行（不需硬體）**：RealView-EB + `arm1176` 跑 `ARM_RVEB_V6` 核心印第一行，先 de-risk 步驟 3–5。 | QEMU 的 `realview-eb` 機型＋`arm1176` CPU 現成；本專案 `pe_realview.c` 已在 tree，是 RealView 板級層。 | 只需把 `ARM_RVEB_V6` 設定跑起來、確認早期 console——本專案標「推論可行、未試」（DESIGN §7），沒人替我們驗過這組合。 | S–M |
| 1 | 取得 pwnDFU、dump ROM/SRAM。 | **NyanSatan/S5Late-8723 全包**：`pwn`→pwnDFU，`dump 0x20000000 0x10000`（ROM）、`dump 0x22000000 0x30000`（SRAM）。本 Mac 直接跑。 | 無（只要接上實體 nano 6）。**目前沒接裝置。** | S |
| 2 | 還原 S5L8723 memory map 與週邊基底。 | **S5L8720 的圖幾乎全套可借**：N72 u-boot/linux 的 board 檔已把 S5L8720 的 UART/VIC/timer/clock/DRAM 位址寫死；q3k/freemyipod 的 bootrom 研究；die-shrink 關係讓多數位址沿用。 | 只需核對 8723 與 8720 的差異（用步驟 1 的 dump 比對），不是從零逆向。 | S–M |
| 3 | 寫 S5L8723 XNU 板級層（WO-K1..K4）。 | **骨架抄 `pe_s5l8740_n31.c`**（已在實體 nano 7 開機成功）；**暫存器值抄 N72 的 S5L8720 驅動**；ARM1176 CP15/cache 已在 `NT-wo-kernel` patch 做好一部分。 | 把兩邊拼起來、填 8723 的值；處理 ARM1176 vs Cortex-A5 差異（VFPv2 只 d0–d15、CP15 屏障、erratum）——這些是 8720/A5 之間沒有單一現成檔，必須自己合。 | M |
| 4 | 2nd-stage loader：SDRAM init、把 `mach_kernel` 搬到 `0x08xxxxxx`、填 boot_args、跳核心。用 S5Late `boot` 送入。 | **SDRAM init 抄 N72 u-boot 的 S5L8720 DRAM 碼**（同 K4X51 系列 Mobile DDR）；S5Late `boot` 負責送入與跳 entrypoint；Image1 封裝格式 S5Late 原始碼已有。 | XNU `boot_args`/devicetree 結構要對齊本專案自己的 XNU（這是我們獨有的，無現成）；確認 bootrom 是否已初始化 SDRAM 以決定要不要自初。 | M |
| 5 | XNU 早期 console 把第一行寫進 SDRAM log ring。 | **直接用 `pe_s5l8740_n31.c` 的 NLOG ring 機制**（magic `'NLOG'`、`0x40000`）——免焊線、已在實體 nano 7 驗過。 | 只需把 ring 的實體位址換成 8723 的 SDRAM、確保 cache/MMU 打開前就能寫。 | S–M |
| 6 | **把第一行讀回來**（主要卡點）。 | 兩條都有前例：(a) reboot 回 S5Late pwnDFU 用 `dump` 讀 SDRAM ring；(b) 核心內最小 USB EP0 回應器——`pe_s5l8740_n31.c` 的 EP0 VREQ `0xE3` 機制是現成樣板。 | (a) 取決於 warm reset 後 DDR 內容是否保留（未確認）；(b) 要在核心裡寫一個最小 USB 驅動——S5L8720 的 USB OTG 驅動 N72 linux 有，可移植，但接到我們的 XNU 早期階段是自己做。 | M |

### 工作量總估與判斷（前人優先）

- **絕大多數步驟都有對口的前人成果可抄**，不是死路也不用重造輪子：漏洞（S5Late-8723）、驅動（N72 的 S5L8720 u-boot/linux）、XNU 板級骨架與免焊線 log（本專案 nano 7 的 `pe_s5l8740_n31.c`）、核心本體（`NT-wo-kernel`）。
- **真正要自己做的只有三處**，都是「兩套現成之間沒有單一現成檔」：(1) 把 S5L8720 驅動值填進 nano 7 的 XNU 骨架並處理 ARM1176/A5 差異（步驟 3）；(2) boot_args 對齊本專案 XNU（步驟 4）；(3) 第一行 log 的回讀管道（步驟 6）。
- **三個卡點**：手邊沒接實體 nano 6；步驟 6 的可觀測性；8723 vs 8720 的少數差異需用 dump 核對。
- **最省力開局（不需硬體、現在就能做）**：步驟 0，先在 QEMU（arm1176）把 ARM_RVEB_V6 印出第一行，順便驗 DESIGN §7 標「未試」的設定；符合 `[[feedback-device-spike-cheap-path-first]]` 先走便宜路徑。
- **哪裡「自己做」可能勝過現成**：N72 走的是 **Linux**，我們要的是 **XNU**——所以不能整包拿 N72 的 Linux 來用，只能借它的**裸機驅動值與 DRAM/USB 時序**，上層仍走本專案已驗證的 XNU 板級架構。比較依據：Linux 與 XNU 的 boot_args、devicetree、IOKit 驅動模型完全不同，硬套 N72 Linux 無法載我們已連結好的 `mach_kernel`；借低階暫存器序列則省最多且風險最低。

---

## 沒查到 / 待確認清單

1. **S5L8723 的確切 memory map**：SDRAM 基底（推論 `0x08000000`）、UART/VIC/timer/clock 的實際暫存器基底。晶片頁是 stub；要靠步驟 1–2 的 dump 自己還原。`[未確認]`
2. **nano 6 外部 UART 測試點/針腳**：公開查不到。SoC 內有 UART、RetailOS 能用，但實體除錯線位置無文件。`[未確認]`
3. **freemyipod 主頁「untethered 程式碼執行」對 nano 6 的確切含意**：可能是刷 patched RetailOS 的持久路徑，與 bootrom 漏洞（tethered）不同層；未逐字核實該頁。`[未確認]`
4. **warm reset 回 DFU 後 SDRAM 內容是否保留**（決定步驟 6 能不能走「dump 回讀」而不必寫核心內 USB）。`[未確認]`
5. **S5L8723 SDRAM 初始化序列**：是否 bootrom 已初始化、或 2nd-stage 要自己做；抄 S5L8720/U-Boot 的程度。`[未確認]`
6. **nano 6 有沒有相容 3D 核心**：DESIGN §8 已標「目前沒有證據」；與第一行 log 無關，但影響後續圖形。`[未確認]`

## 來源一覽

- 本機 repo（commit 於 `NanoTranslate/docs/SOURCES.md`）：
  - `prior-art/wInd3x`（`3c0f2a6f36424cfa9d6ba5826e9461c45bd551f9`）：`README.md`、`pkg/exploit/s5late_n7g.go`、`pkg/devices/devices.go`。
  - `prior-art/darwin-on-arm-xnu`（`707bfdc4e9a4`）：`pexpert/arm/pe_s5l8720x.c`（全 stub）。
  - `prior-art/n72-gles`（`10239040`）、`prior-art/n72-string`（`c8c246e6`）：N72＝iPod touch 2G＝**S5L8720、ARM1176+VFP**，確認同族。freemyipod **N72 u-boot（`1af1ab2e`）/ linux（`3686f9ae`）** 只在 SOURCES.md 記提交號（未複製）——S5L8720 驅動的首選移植來源。
  - `NT-wo-kernel/xnu/pexpert/arm/pe_s5l8740_n31.c`（nano 7 實機板級層，模板）、`NT-wo-kernel/NOTES.md`、`NanoTranslate/docs/DESIGN.md` §7–§9。
- 線上（本次用內建瀏覽器抓取，2026-12-12）：
  - [NyanSatan/S5Late-8723](https://github.com/NyanSatan/S5Late-8723)（README＋`S5Late` 主程式）——nano 6 可用的 bootrom 漏洞實作。
  - [freemyipod S5Late](https://freemyipod.org/wiki/S5Late)、[freemyipod iPod nano 6G](https://freemyipod.org/wiki/Nano_6G)、[freemyipod EmCORE/iPodNano6G](https://freemyipod.org/wiki/EmCORE_Installation/iPodNano6G)（emCORE 已廢棄、不會有 6G port）。
  - [The Apple Wiki S5L8723](https://theapplewiki.com/wiki/S5L8723)、[The Apple Wiki S5Late](https://theapplewiki.com/wiki/S5Late)。
  - [freemyipod RetailOS Options](https://freemyipod.org/wiki/RetailOS_Options)（`tpodlogprint_to_uart`，經搜尋結果）。
  - [m-gsch/S5Late](https://github.com/m-gsch/S5Late)（原版，只 nano 7）。
