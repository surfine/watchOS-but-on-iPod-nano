# 來源、授權與確切提交號

記錄日期：2026-12-12。提交號是研讀當下 `git ls-remote HEAD` 或本機複本 `git rev-parse HEAD` 的結果。授權欄「NOASSERTION」表示 GitHub 的授權偵測沒有給出單一 SPDX，需要看 repo 內檔案；標「未核」的還沒逐檔確認。

## 本機已複製（`prior-art/`，淺複本）

| 專案 | 分支 | 提交 | 授權 | 讀了什麼、拿來做什麼 |
|---|---|---|---|---|
| tiann/iDroid | 預設 | `45d4d3555579f8559c50af30fed0b27c101c5cef` | GPL-3.0 | `fw/isa_census.py`（mask/value 普查）、`tools/fwprep/cache.go`（準備期同尺寸原地改寫＋跳板、還原清單）、`kernel/isa_compat.cpp`（SIGILL 模擬後備）、`loader.cpp`、`commpage.cpp`。借鑑普查方法與「準備期改寫＋還原清單」；**不照搬 SIGILL 後備**，因為 ARMv6 會把部分 Thumb-2 默默解成 BL 半條，不會陷入（見 EXPERIMENTS E-03）。GPL-3.0：只借概念，沒有複製程式碼。 |
| n72-linux/touchHLE（`n72-native`） | n72-native | `bfc4b01ade58a941c592f95b691bb039daf6fc60` | MPL-2.0 | `N72-NATIVE-PLAN.md`、`src/cpu/native.rs`、`native_selftest.rs`。借鑑：恆等映射原生執行、`ldr pc,[pc,#-4]` 入口 stub、SVC 閘門表放在 ±32 MiB 內、user `bkpt` 以 SIGBUS 抵達、ARM1176 VFPv2 沒有 `vmov #imm`。這個 fork 不得回推上游。 |
| n72-linux/n72-gles | 預設 | `10239040f6decb4d5ceff9d5d8cb87c1f64533d6` | MIT | iPod touch 2G 實機驗證過的 MBX Lite GLES 1.1 驅動。可交叉核對 NanoEmu 的 MBX 模型；跑不了 GLES2 著色器。 |
| n72-linux/n72-string | 預設 | `c8c246e641b63132b6d133e7bc2bd20847dc7c94` | MIT | ARMv6 字串／記憶體函式。**已採用**：`memset.S` 原樣作為 `replacements/n72_memset.S`（E-13 對照勝過我們的 C 版）。memcmp.S 尚未用上。 |
| darwin-on-arm/xnu | 預設 | `707bfdc4e9a46e3612e53994fffc64542d3f7e72`（2016-02-12） | APSL-2.0 | `osfmk/arm/armv/cpufunc-v6.s`、`pexpert/arm/pe_s5l8720x.c`、makedefs 的 S5L8720X / ARM_RVEB_V6。與專案 xnu 對照（見 DESIGN §7）。 |
| freemyipod/wInd3x | 預設 | `3c0f2a6f36424cfa9d6ba5826e9461c45bd551f9` | GPL-2.0 | S5L8723/N20 的 bootrom 漏洞與 DFU 載入；實機上載入自製核心的路徑。 |
| N64Recomp | 預設 | `598ce2080004a5672d604dceadbda436045307b7` | MIT | 靜態重編譯的函式級結構、函式替換表的做法（我們的 SHA-1 替換登記借鑑這個）。 |

## 只記錄提交號（未複製）

| 專案 | 提交 | 授權 | 用途 |
|---|---|---|---|
| n72-linux/linux（n72） | `3686f9ae59c77f66522c19c97feced80aef50a9a` | 推論 GPL-2.0（Linux 本體；GitHub 顯示 NOASSERTION，未核） | S5L87xx 驅動參考 |
| n72-linux/u-boot（n72） | `1af1ab2e64d7fbe9c68362b38b3ee3d6ac0c6084` | 推論 GPL-2.0+（GitHub 顯示 NOASSERTION，未核） | 開機鏈參考 |
| nfzerox/iOSOniPodNano | `a89d68642d1ac50bca94be6c42b58fa25440550d` | MIT | iPod nano 上跑 iOS 的前例 |
| Garysss123/xnu-hd2 | 未記 | Other（未核） | HD2 上的 XNU 移植前例 |
| revng/revng | `bb735a4cc038168918d2d478d3e75d258bc669e2`（develop） | GPL-2.0 | QEMU TCG 為前端的靜態二進位翻譯；我們不用它的 LLVM 後端（裝置端不跑 LLVM），借鑑 CFG 恢復與跳躍表處理 |
| simd-everywhere/simde | `a4c71b1e3898044c2acebabf58919216bf373781` | MIT | NEON 內建函式的純 C 實作，作為 NEON 熱點替換的來源（WO-06） |
| blacktop/ipsw | `5c43873c153ac8c45382ac2afc0729d08881335a` | MIT | dyld shared cache 格式參考 |
| angr/pypcode | `c43e8d3c5cdbfc03b63ac27af84b49931442dbb1` | NOASSERTION（未核） | SLEIGH 語意，可作第三個指令語意 oracle（未使用） |
| QEMU | NanoEmu 內附 9.1.2 | GPL-2.0 | TCG 插件 API（`contrib/plugins/hotblocks.c` 是 `tools/qemu-plugin/ntblocks.c` 的基礎） |
| Ghidra SLEIGH | — | Apache-2.0 | 未使用；保留為語意交叉核對 |
| MAMBO（beehive-lab） | — | Apache-2.0 | ARM 上的動態翻譯框架；只參考，不上裝置 |
| unicorn-engine/unicorn | pip 2.1.4 | GPL-2.0 | 差分測試的兩個 CPU 模型（Cortex-A7、ARM1176） |
| capstone | pip 5.0.9 | BSD-3-Clause | 反組譯 |
| GNU binutils（arm-none-eabi） | 本機 Homebrew | GPL-3.0 | 第一個 ARMv6 合法性 oracle：`-march=armv6kz -mfpu=vfpv2` 拒絕 v7/VFPv3 編碼 |

## 我們寫的、會進成品的程式碼

`nt/`、`tools/`、`tests/`、`replacements/` 全是這個專案自己寫的。`tools/qemu-plugin/ntblocks.c` 由 QEMU `hotblocks.c`（GPL-2.0-or-later）改寫，維持 GPL-2.0-or-later，只在 Mac 端用、不進裝置。`replacements/zlib_adler32_vec.c` 用 zlib 的 `NO_DIVIDE`／`CHOP`／`MOD` 巨集寫法（zlib 授權），只取公開演算法。

## 授權注意

- 進裝置的翻譯產物來自 Apple 原廠二進位，不能散布；工具本身可以公開。公開 repo 只放工具與文件，不放 `build/`、`results/` 裡由韌體導出的資料。
- iDroid 是 GPL-3.0：只借概念。若要直接搬 `isa_compat.cpp` 的程式碼，整個運行時元件要跟著 GPL-3.0。
- touchHLE fork 是 MPL-2.0：檔案層級 copyleft，改它的檔案要公開那些檔案。

## 對照用（E-13）

| 來源 | 授權 | 用途 |
|---|---|---|
| darwin-on-arm `osfmk/arm/crt/udivsi3.s` | BSD（檔頭，Apple 2008–2009） | 與 `__nt_udiv` 對照，未採用（較慢） |
| edk2 ArmPkg `CompilerIntrinsicsLib/Arm/memmove.S`（NanoEmu 內附 QEMU 9.1.2 的 roms） | BSD-2-Clause-Patent | 與我們的 memmove 對照，未採用（逐位元組） |
| Python 3.15 `math.fma` | PSF | fma64 的獨立正確性 oracle |
| musl v1.2.5 `src/string/memmove.c`、`src/string/arm/memcpy.S`（2026-12-12 從 git.musl-libc.org 取 tag v1.2.5，放在 `prior-art/musl-v1.2.5/`） | MIT（musl）；`memcpy.S` 檔頭為 Android Open Source Project BSD-2-Clause | **已採用**：取代我們的 memmove（E-13） |

