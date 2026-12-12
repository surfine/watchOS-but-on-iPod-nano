# NanoTranslate 設計

目標：讓真實 watchOS 2.x 的 armv7k 使用者空間程式碼，在 iPod nano 6（S5L8723、ARM1176JZF-S、ARMv6KZ + VFPv2、64 MiB RAM）上以原生速度執行。做法是 Mac 端預先（AOT）靜態翻譯，裝置上只有翻譯好的 ARMv6 機器碼、入口 stub 和幾個小型執行期 helper，沒有 JIT、LLVM 或 CPU 模擬器。

本文件分三種陳述：**已實作並驗證**（有測試或實驗編號）、**已實作未上機**、**設計（未實作）**。

## 1. 總體架構

```
Mac 端（每個 OS 版本做一次）                                裝置端
dyld shared cache / Mach-O                                 原 cache（位址不變，資料不動）
  │ 函式邊界：LC_FUNCTION_STARTS + data-in-code              + 入口 stub 蓋在被翻譯函式的起點
  │ 閉包：從根出發，沿 bl/b/blx、島、symbol stub、fallthrough  + __NT_TEXT：翻譯後的 ARMv6 碼
  ▼                                                          + 執行期 helper（__nt_udiv 等）
FunctionXlator（逐函式）                                    + 每執行緒 D bank（TPIDRURW）
  解碼 → liveness → 降級 → GNU as（armv6kz/vfpv2 當 oracle）
  ▼
連結（-Ttext 0x3f000000）→ blob + manifest（函式、stub、反向對照）
  ▼
差分測試：Unicorn Cortex-A7 跑原碼 vs ARM1176 跑翻譯碼
```

已實作並驗證：整條管線（E-04、E-07）。

## 2. 執行模型：保位址

- **原函式位址不變**。所有資料（ObjC 方法表 IMP、Block invoke、vtable、C 函式指標、`__DATA` 裡的任何程式碼指標）都繼續指向原位址。被翻譯函式的起點蓋一個入口 stub，跳到翻譯碼：
  - 4 位元組對齊的 Thumb 起點：`bx pc; nop; ldr pc,[pc,#-4]; .word T`（12 bytes）
  - 2 位元組對齊：`nop; bx pc; ldr pc,[pc,#-4]; .word T`（14 bytes）
  - ARM 起點：`ldr pc,[pc,#-4]; .word T`（8 bytes）
- 翻譯函式之間直接 `bl`，不經 stub。間接呼叫（`blx rX`、`bx rX`、`ldr pc`）到原位址 → 經 stub。回傳用翻譯碼的 LR，原地返回。
- 只含 Thumb-1 的函式（BL 的 J1=J2=1）與 ARMv6 合法的 ARM 函式**原地原生執行**，不翻譯。
- 由原碼裡的 linker 分支島（`ldr.w ip,[pc,#4]; add ip,pc; bx ip`，本身是 Thumb-2）一律繞過：翻譯碼直接跳目的地；ARM `__picsymbolstub4` 是 ARMv6 合法碼，原生執行，閉包跟著 lazy pointer 走。

已實作並驗證（E-04、E-07）。

## 3. ARMv7 → ARMv6 降級（第 3 項）

順序：能 1:1 換成 A32 的直接換；多指令慣用法用 pattern；剩下的用 liveness 找空暫存器做小序列；真的複雜的呼叫 helper；整段 NEON 熱點用替換。

| 原指令 | ARMv6 降級 | 狀態 |
|---|---|---|
| Thumb-2 整數（大多數） | 對應 A32（含條件碼） | 已驗證 |
| IT 區塊 | 吸收成條件碼；多指令序列用跳過分支 | 已驗證；IT 內 16 位元指令不設旗標（E-07 bug 2） |
| `movw/movt`（+`add rX, pc`） | `ldr rX,=常數`（PC 讀值摺成常數） | 已驗證 |
| `ubfx/sbfx/bfc/bfi/mls/rbit` | 移位／遮罩序列；`rbit` → helper | 已驗證（fuzz） |
| `udiv/sdiv` | `__nt_udiv/__nt_sdiv` helper（保旗標、保暫存器）；`clz` 對齊後跳進展開的 32 步比較減法，商 s 位時只跑 s+1 步 | 已驗證（fuzz 3000 組）；strtol ×1.52（E-10） |
| `cbz/cbnz` | `cmp + beq`；旗標活著時 `mrs/msr`；沒空暫存器時借一個 push | 已驗證（fuzz） |
| `tbb/tbh` | `add pc, pc, rIdx, lsl #2` + 分支表；沒有 data-in-code 時由索引的遮罩或 `cmp` 上界推表長 | 已驗證（fuzz、memmove） |
| `ldrd/strd` 奇數對或大偏移、寬偏移 `ldrh` | 拆兩條或先算位址 | 已驗證 |
| `ldrex/strex [rN,#off]` | 先 `add t, rN, #off` | 已驗證（fuzz） |
| `ldrexd/strexd` 非偶數連號對 | 經一對指令沒用到的偶數連號暫存器：liveness 找空的，找不到就 push/pop 借一對 | 已驗證（fuzz，兩條路徑）；借用時 push 寫堆疊，假設不清 ARM1176 的 local monitor（不同位址），實機未驗證 |
| `orn`、不可編碼立即數 | `mvn/orr`、常數載入到空暫存器 | 已驗證 |
| `add rD, pc, rM`、`ldr rD,[pc, rM]` | PC 值先載入空暫存器 | 已驗證（fuzz） |
| ARM 模式跳躍表 `add rT, pc, #imm` … `ldr rO, [rI, rT]` … `add pc, rO, rT` + 32 位元偏移表（data-in-code kind 4） | `rT` 改成載入**翻譯後**表的位址，`add pc` 照抄，後面接 `.word L目標 - 表頭`。條件：`rT` 之後被明確讀到的地方只能是同一張表的 `ldr` 或 `add pc`；到達呼叫或函式出口時仍未改寫則視為編譯器暫存值，不算讀取 | 已驗證（fuzz，含基底提前設定）；CF 的 CFBasicHash 系列 16/17 函式可翻譯，未做函式級差分 |
| `dmb/dsb/isb` | 刪除（單核、使用者模式） | 設計假設：S5L8723 單核 |
| VFPv3 `vmov.f #imm` | `vldr` 常數池 | 已驗證 |
| 定點 `vcvt` | VFPv2 整數轉換 + 精確 2 的次方乘法；f64 結果放低字並延伸 | 已驗證（fuzz） |
| d16–d31 | 先改名到函式沒用到的 d0–d7；不夠的放**每執行緒 D bank**（§6） | 已驗證（fuzz、libm） |
| NEON 64 位元按位運算、清零、同暫存器 `vorr`、`vmov.iN` | 整數半字運算、常數載入、`vmov.f64` | 已驗證（fuzz） |
| `vld1/vst1` | 整數 `ldr/str` + `vmov`，IT 內用跳過分支（非對齊需 SCTLR.U=1，WO-K3） | fuzz 已驗證；實機未驗證 |
| NEON 整數向量 `vdup`（核心暫存器或 lane）、`vmovn`、`vmovl`、`vshll`、`vneg`、`vrev64` | 每個 32 位元半字搬到整數暫存器處理（`uxtb16`／`sxtb16`、`pkhbt`／`pkhtb`、`rev`）；Q 拆成兩個 D；`vneg.s8/.s16` 用 SWAR 算式，不動 GE 旗標 | 已驗證（fuzz，E-12） |
| NEON f32 向量 `vadd`／`vsub`／`vmul`（含 by-scalar `Dm[x]`）、`vdup.32`、`vneg.f32` | 每個 lane 一條 VFPv2 `.f32` 運算；外面包一個 FPSCR 視窗（下節）；by-scalar 時寫到 scalar 所在 S 的 lane 排最後 | 已驗證（fuzz 含次正規數與 NaN，E-12） |
| VFPv4 `vfma/vfms/vfnma/vfnms.f64` | 呼叫 `__nt_fma64`：整數算出精確乘積再只捨入一次（`nt/runtime_fma64.c`），依 FPSCR 的 FZ、DN、RMode | 已驗證（fuzz、libm `_logl`）；每次約 300 條指令 |
| NEON 整數算術 `vadd/vsub.i8–i64`、`vmul/vmla/vmls.i16/i32`、`vmull/vmlal/vmlsl.{u,s}{8,16}`、`vshr/vsra`、`vshrn/vrshrn`、`vaddhn` | 8／16 位元 lane 用 SWAR 加減（Hacker's Delight 2-18），進位不跨 lane，不動 GE。16 位元乘法用 `smulbb/smultt`，8 位元先 `uxtb16`／`sxtb16` 拆開。窄化時每個 lane 先在 32 位元裡算完（`uxth`、`uxtah`），所以 `vrshrn` 的捨入進位不會丟。`.i64` 用 `adds/adc`，旗標活著時用 `mrs/msr` 包住 | 已驗證（fuzz，E-15） |
| NEON 按位 d／q 形式、`vbsl/vbit/vbif`、`vorr/vbic.i16/i32 #imm` | 逐字整數運算；bit select 寫成 `x ^ ((x ^ y) & sel)` | 已驗證（fuzz，E-15） |
| `vld1/vst1` 單一 lane 與 all-lanes 形式 `{d[x]}`、`{d[], d[]}` | 一次 `ldr/ldrh/ldrb` 或 `str/strh/strb`，再把值搬進 lane（`pkhbt`、`bic/orr`）或複製到所有 lane；寫回位移量是元素大小 | 已驗證（fuzz，E-15）；非對齊依賴 SCTLR.U=1（WO-K3） |
| `vext`、`vtrn.16/.32` | `vext`：Vn、Vm 先存到堆疊緩衝區，再從位元組偏移讀字回來（QEMU `trans_VEXT`）。`vtrn.32` 是兩個 S 互換；`vtrn.16` 每個字用 `pkhbt/pkhtb`（QEMU `gen_neon_trn_u16`） | 已驗證（fuzz，E-15） |
| NEON f32 `vmla/vmls`（含 by-scalar）、`vcvt` f32↔s32/u32、`vabs.f32` | 每個 lane 一條 VFPv2 運算，包在 FPSCR 視窗裡。NEON 的 `vmla` 不是融合運算，先乘再加，兩次捨入（QEMU `float32_muladd_nf`）。`vabs` 只清掉符號位元 | 已驗證（fuzz 含次正規數與 NaN，E-15） |
| 其餘 NEON 向量運算、VFPv4 `.f32` 融合乘加、fp16 | 熱點用 SHA-1 替換（ARMv6 C），冷的保持阻擋 | 替換機制已驗證（adler32_vec） |

### NEON 浮點：FPSCR 視窗

NEON 的浮點運算不看 FPSCR，固定用「standard FPSCR」：flush-to-zero、default NaN、round to nearest。VFP 的同一種運算則照 FPSCR 走。所以把 NEON f32 lane 換成 VFPv2 運算時，兩者在三種情況不一致（E-12 實測，Unicorn 的 Cortex-A7 NEON 對 ARM1176 VFP，FPSCR＝0）：

| 輸入 | 不一致的 lane 比例 | 原因 |
|---|---|---|
| 含 NaN | 約 80% | NEON 一律回 `0x7fc00000`，VFP 回傳輸入 NaN 的 payload |
| 含次正規數 | 32–41% | NEON 先把輸入當 0，VFP 照原值算 |
| 結果是次正規數 | 100% | NEON 輸出 0，VFP 輸出次正規數 |
| 一般數值（FPSCR 改成 RZ 時） | 11–33% | NEON 固定最近捨入，VFP 依 FPSCR 的 RMode |

處理方式：每條降級後的 NEON f32 指令外包一個 FPSCR 視窗。進去前把 FZ、DN 設 1、RMode 設成 RN；出來時只把這四個模式位元還原成呼叫者的值，lane 運算產生的累積例外旗標保留。加了視窗之後，上面四種情況在 4 種形式 × 2 種 FPSCR 模式 × 12,000 lane 中都是 0 個不一致。

理由：

1. 不加視窗就是語意錯誤。NaN 與次正規數在圖形與音訊碼裡不罕見，例如 alpha 為 0 時的除法、濾波器尾端的極小值。結果一旦不同，後面的分支就會走別條路。
2. ARM1176 的 VFP11 在 FZ＝1、DN＝1、所有例外陷入都關閉時是 RunFast 模式，次正規數與 NaN 都在硬體處理。不在這個模式時，這類輸入會被丟給核心的 VFP support code 處理（ARM DDI 0274 VFP11 TRM 的 RunFast 一節；未在實機量過）。視窗剛好讓 NEON 降級碼一定跑在 RunFast。
3. 不能改成整個執行緒都設 FZ／DN。同一個函式裡的純量 VFP 碼要 IEEE 語意，例如 libm 的 `sin` 需要次正規數，所以只能在 NEON 指令周圍切換。

成本：每條 NEON f32 指令多 9 條指令（2 次 `vmrs`、2 次 `vmsr`、5 條整數運算）。在 VFP11 上 `vmsr fpscr` 可能要等管線清空，這點未查證也未量測。連續的 NEON f32 指令可以共用一個視窗，但要在指令之間保留一個整數暫存器，目前沒有做。

量測工具：`tools/neon_fp_measure.py` 會產生 `results/neon-fp-ftz.txt`，並有參數 `xlate.NEON_FP_FPSCR` 可以關掉視窗做對照。

### 3.1 cache slide：選項 B，摺出的常數帶重定位（WO-08）

PC 讀值摺成絕對常數，會讓翻譯產物綁定 cache 的載入位址。watchOS 的 shared region 有 slide（E-06 量到 `0xadc8000`），所以採選項 B：翻譯時把每個「原映像位址」的常數記一筆重定位，載入時加上 slide。不採選項 A（核心固定 slide＝0），因為 B 量下來可行（E-10），且 A 要改核心的 shared region 對映邏輯。

- 哪些常數要重定位：摺出的 PC 值（`adr`、`add rX, pc`、`ldr rX, [pc, rM]` 的基底、`movw/movt` + `add pc`）、跳到沒翻譯的原碼（`ldr ip, =原位址; bx/blx ip`、掉出函式尾的延續）。`FunctionXlator.caddr()` 產生這些常數。
- 哪些不用：從 `__TEXT` 讀出的字面值（`ldr rX, [pc, #k]`、`vldr`）。cache 的 slide info v1 只涵蓋可寫的 `__DATA` 對映，`__TEXT` 內的值永遠不加 slide，翻譯碼照抄即可。單獨的 `movw/movt` 也不加。`__NT_TEXT` 內部的參照（`F_`、`L` 標籤）不加，因為 `__NT_TEXT` 固定在 `0x3f000000`。stub 的 `.word T` 指向 `__NT_TEXT`，所以 stub 位元組不變，只有寫入位址要加 slide。
- 實作：`caddr()` 把常數寫成 `ldr r, =NT_SLIDE+值`；連結時 `--defsym NT_SLIDE=0 --emit-relocs`，ld 在輸出 ELF 保留對 `NT_SLIDE` 的 R_ARM_ABS32。`tools/ntc.py` 把這些位置收成 manifest 的 `slide_relocs`（相對 blob 的位移）。常數池去重時，`NT_SLIDE+v` 和同值的純常數 `v` 分開存放。
- 代價：libc 閉包每 KB 翻譯碼約 10.7 筆，每一頁都有。slide 每次開機不同，所以 `__NT_TEXT` 的檔案頁不能原樣映射。修正後的頁仍可讓所有行程共用，因為同一次開機裡所有行程的 slide 相同。修正有兩種做法：一是開機時一次複製並修正，每頁都變成髒頁；二是 pager 缺頁時依每頁索引修正，頁仍可丟棄、重讀。`.nt` 格式帶每頁索引，兩種做法都支援（`docs/NTFORMAT.md`）。
- 驗證：`bash tests/run_all.sh --slide 0xadc8000` 讓兩台 `Machine` 都把 cache 映射在 `+slide`，對 `__DATA` 套 slide info，對 blob 套重定位，stub 寫在 `+slide`。libz、libc、libm、platform 全部通過，不帶重定位的對照組會讀到未映射位址（E-10）。已實作並驗證（Unicorn），未上機。

## 4. 位址對照（第 4 項）

| 對象 | 處理 | 狀態 |
|---|---|---|
| Mach-O／cache 函式 | LC_FUNCTION_STARTS + 呼叫點推模式；data-in-code 跳過表 | 已驗證 |
| ObjC IMP、Block invoke、vtable、C 函式指標 | 不改資料；入口 stub 接住 | 已驗證（間接呼叫經 stub） |
| 中段入口（被 b/bl 跳入） | 函式內用 label；起點是資料時在入口放 stub | 已驗證（E-07 bug 3） |
| 只經資料表到達的程式碼（如解譯器的 label 表） | 用 cache 的 slide info 列出 `__DATA` 裡所有指向 `__TEXT` 的指標，當成入口集合 | 設計 |
| 例外處理落點（landing pad） | `nt/lsda.py` 從 `__unwind_info` 的 LSDA 索引與 `__eh_frame` 的 FDE 取 LSDA，讀 call-site 表得到落點；被翻譯函式的落點加入閉包入口。落點有空間就放 entry stub，放不下改放 trap（Thumb `udf #0x4e`／ARM `udf #0x4e4e`，核心查 trap 表），連 trap 都放不下記為衝突（目前 0 個） | 已實作；沒有跑過真正的例外拋接（E-10） |
| 回溯／unwind | armv7k 用 DWARF／compact unwind（不是 SjLj）。翻譯碼的 PC 不在原映像裡，所以 unwinder 的「PC → unwind 資訊」要先經 NT→原位址反向表（manifest 的 `reverse`、`.nt` 的反向表，由 L 標籤產生）。呼叫點的堆疊佈局與原碼一致（spill 只包住單一非呼叫指令、序言原樣保留），所以原 CFI 可直接套用 | 反向表已實作並驗證：呼叫點反查與 lockstep、參考機一致（`tests/test_revmap.py`）；unwinder 改用反向表是設計 |
| `dladdr(LR)`、`_dyld_get_image_header_containing_address` | 同一張反向表 | 設計 |
| `objc_autoreleaseReturnValue` 的 LR 標記 | 檢查不到 Thumb `mov r7,r7` 就走一般路徑，語意正確只少一個最佳化 | 推論，未驗證 |
| 跨版本 | 替換用原函式位元組的 SHA-1 當鍵，位元組相同的函式跨版本共用 | 已實作 |

## 5. ABI（第 5 項）

翻譯是逐指令保語意，暫存器、堆疊、資料佈局都和原碼一致，所以 armv7k AAPCS16 自然保留：r9 caller-saved、d8–d15 callee-saved、浮點參數走 VFP 暫存器、16 位元組堆疊對齊。spill 只在單一指令周圍 push/pop，不跨呼叫。

只有三個明確的原生介面要做轉換：

1. **替換函式**（GCC `-march=armv6kz -marm -mfloat-abi=hard`）：純量參數規則與 armv7k 相同；但 GCC 假設 8 位元組堆疊對齊。規定替換函式必須是葉函式，或在回呼 armv7k 碼前自行對齊到 16。
2. **執行期 helper**：只用 r0（與 r1 輸入），其他暫存器與旗標全保留。
3. **系統呼叫**：`svc` 與 r12 號碼的約定與 armv7 相同，核心端照舊。

## 6. 每執行緒 D bank

VFPv2 只有 d0–d15。函式用到的 d16–d31 先改名到函式沒碰的 d0–d7；還不夠時，其餘的放在每執行緒 152 bytes 的 bank（16 × 8 給 d16–d31，3 × 8 給借用暫存器的保存槽）。每條用到 bank 的指令：

```
mrc p15,0,t,c13,c0,2        @ TPIDRURW = 本執行緒 bank
vstr dV,[t,#128]            @ 借一個這條指令沒用到的 D
vldr dV,[t,#8*(N-16)]
<指令，dN 換成 dV>
mrc p15,0,t,c13,c0,2
vstr dV,[t,#8*(N-16)]
vldr dV,[t,#128]
```

NEON 的 q8–q15 就是 d16–d31 兩兩一組。降級時 Q 先拆成兩個 D，再各自改名或放進 bank，所以一個 Q 的兩半可能落在不相鄰的暫存器。降級碼只透過 32 位元的 S 半字或 `vmov r, r, d` 存取它們，所以不相鄰也沒關係。

語意上 d16–d31 是 caller-saved，bank 放在每執行緒記憶體就等同硬體暫存器。需要核心為每個執行緒配 bank 並在 context switch 時保存／恢復 TPIDRURW（WO-K2）。成本高（每條多 6 次記憶體存取），只用在少數溢出暫存器上；熱函式應改用替換或區段暫存器配置。

## 7. 核心（第 7 項）

專案 xnu（`nano7-watchos/src/xnu`，MasterVersion 13.0.0）是 darwin-on-arm 血統：`osfmk/arm/armv/cpufunc-v6.s`、`pexpert/arm/pe_s5l8720x.c` 與 darwin-on-arm 位元相同，makedefs 保有 `ARCH_FLAGS_ARM_S5L8720X=-arch armv6` 與 ARM_RVEB_V6。與 darwin-on-arm 的差異集中在 `cache.s`（34 行）、`vfp.s`（177 行）、`pmap.c`（750 行）、`locore.s`（36 行）。

路線：**直接編 ARMv6 核心，不翻譯 kernelcache**。E-08 已經讓 S5L8720X 設定全部編譯通過，連結只缺 13 個符號（ARMv7 cache 函式、armv6 compiler-rt、N31 板級符號）。後續工單：WO-K1（S5L8723 板級層）、WO-K2（TPIDRURW 保存與 D bank）、WO-K3（SCTLR.U＝1 允許非對齊存取）、WO-K4（ARM1176 的 cache／TLB 維護、ASID）。上真機前可先用 QEMU 的 RealView EB 機型配 arm1176 跑 ARM_RVEB_V6 設定（推論：機型與 CPU 組合可行，未試）。

## 8. 圖形（第 8 項）

- watchOS 2.x 的 UI 路徑：backboardd／Carousel → QuartzCore 合成 → IOMobileFramebuffer／IOSurface。專案在 nano 7 上已有 NanoGLES 與 MBX 翻譯器，並用核心端 `NONBLACK-PICK` 等機制把 surface 送上螢幕。
- nano 6 的螢幕是 240×240 RGB565（`.statem/discord-nano6g-notes/N6G_ADDRESS_MAP.md`，framebuffer `0x089c0000`）。watchOS 38 mm 是 272×340，需要縮放或裁切。
- **S5L8723 有沒有可用的 3D 核心，目前沒有證據**。設計先假設純 CPU 合成：QuartzCore 的 CPU 後端 + 核心端把最終 surface 轉成 RGB565 縮放後送 LCD。n72-gles（MBX Lite，touch 2G 實機驗證）只在確認 nano 6 有相容 GPU 時才接。
### 8.1 S5L8723 圖形硬體查證（WO-G1，2026-12-12）

結論先寫：**沒有找到 nano 6 有 2D 或 3D 加速器的證據，也沒有證據說沒有**；LCD 控制器的暫存器、像素格式、DMA 都沒有公開資料。設計維持純 CPU 合成。下表每一列標明可信度。

| 問題 | 結論 | 狀態 | 來源 |
|---|---|---|---|
| SoC 與 CPU | Samsung S5L8723（Apple 339S0104），ARM1176JZF-S，64 MiB PoP mDDR（K4X51323PI），代號 N20，UpdaterFamilyID 36 | 已確認 | [freemyipod: Nano 6G](https://freemyipod.org/wiki/Nano_6G)、[Hardware](https://freemyipod.org/wiki/Hardware) |
| 零件表有沒有獨立 GPU 晶片 | 零件表只有 NAND、Cirrus 音訊、Dialog PMU、Si4706 FM、Cypress 觸控、Intersil 影像驅動；沒有 GPU 晶片 | 已確認，但 GPU 若在 SoC 內本來就不會列，**不能反推沒有 GPU** | 同上 Nano 6G 頁 |
| S5L8723 內有沒有 MBX／PowerVR | 沒有任何 nano 6 的文件或程式碼提到 | **未確認** | 搜尋 freemyipod wiki（LCD、MBX、PowerVR、8723 皆無 nano 6 命中）、wInd3x（`prior-art/wInd3x`，只有 bootrom 漏洞與 nano 3／5 的時鐘閘；`cmd/wInd3x/cmd_spew.go:190-210` 的 `n3gates` 是 nano 3 的）、n72-gles／n72-string／iDroid／touchHLE／darwin-on-arm-xnu 全文搜尋 `8723`、`nano 6`、`N20` 無相關命中 |
| 鄰近世代有沒有 | iPod touch 2G（S5L8720，N72AP）裝置樹有 `/arm-io/mbx`（暫存器 `3B000000:01000000`、`39400000:00001000`，中斷 0x35，`dma-parent = dmac1`）與 `/arm-io/clcd`（`38900000:00002000`）；nano 5G（S5L8730）的時鐘閘表列了 `MBX-3D`、`MBX-bus`、`MBX-core`、`CLCD`、`CLCD-OTF`、`SCALER`、`MIXER`、`MIPI-link`。這只證明相鄰世代的 SoC 設計裡有 MBX 時鐘閘，**不代表 S5L8723 有或啟用** | 鄰近世代已確認；nano 6 未確認 | [S5L8720 Device Tree](https://freemyipod.org/wiki/S5L8720_Device_Tree)（出處是 chronicdev 的 N72AP 裝置樹）；[Nano 5G 頁的 Clock Gates](https://freemyipod.org/wiki/Nano_5G)；n72 的 MBX Lite 驅動見 [n72-gles README](../prior-art/n72-gles/README.md) |
| 螢幕面板 | LH154Q01-TD01，1.54"，240×240，**單線 MIPI DSI**，需要 3 V 與 1.8 V 供電與背光驅動 | 已確認（第三方拆機／逆向） | [circuitvalley: Driving iPod Nano 6 MIPI LCD](https://www.circuitvalley.com/2020/01/spi-mipi-bridge-fpga-verilog-hdl-ipod-nano-nano-lcd-iphone-mipi-lcd.html)；[Hacked Gadgets 對 mikeselectricstuff 影片的摘要](http://dev.hackedgadgets.com/2013/12/10/reverse-engineering-the-ipod-nano-6-lcd/) |
| 面板端像素格式 | DCS `0x3A` 設定像素格式：`0x55`＝16 bpp（RGB565）、`0x77`＝24 bpp。DSI 長封包一列 16 bpp＝0x1E0（480）位元組、24 bpp＝0x2D0（720）位元組 | 已確認，**這是面板端，不是 SoC 的 LCD 控制器暫存器格式** | circuitvalley 同頁 |
| 實機 framebuffer | `0x089c0000`，240×240 RGB565，stride 480，長度 0x1C200（結束於 `0x089dc200`），實機讀回確認 | 已確認（專案內實機唯讀探測，2026-11-25） | `nano7-watchos/.statem/discord-nano6g-notes/N6G_ADDRESS_MAP.md` §3、§6 |
| SoC 側 LCD 控制器暫存器 | 外部提供的地圖寫 `N6G_LCD_CTRL_BASE 0x38500000`，專案筆記只當線索。**注意：S5L8720 裝置樹裡 `0x38500000` 是 `/arm-io/amc`（外部記憶體控制器，size 0x3000），不是 CLCD（`0x38900000`）**，所以這個位址很可能是錯的或屬於不同的版圖 | **未確認，且有互相矛盾的線索** | N6G_ADDRESS_MAP §3；S5L8720 Device Tree（同上） |
| LCD 的 DMA | 面板是 DSI，SoC 側應有 MIPI DSI 主機＋顯示 DMA 掃描輸出；nano 6 沒有任何文件描述。S5L8720 的 `mbx` 節點有 `dma-parent = /arm-io/dmac1`，但那是 MBX 的 | **未確認** | — |
| freemyipod 對 nano 6 的支援程度 | 狀態表：nano 6 的 LCD、背光、SDRAM 驅動都標 No，Linux 標 WIP，Rockbox No；表中 nano 6 只有 UART 與代碼執行是 Yes，USB、I2C、SPI、音訊、NAND 都是 No | 已確認 | [freemyipod: Status](https://freemyipod.org/wiki/Status) |

沒有 Linux 驅動可抄：n72 的 Linux／u-boot 只涵蓋 touch 2G，nano 6 不在 [freemyipod 的 Linux 支援清單](https://freemyipod.org/wiki/Linux)（2、3、5、7 代）。

對設計的影響：

1. **先假設沒有可用的 2D／3D 加速器**。要確認只有兩條路：讀 nano 6 的韌體裡有沒有 `mbx`／`clcd`／`scaler` 驅動字串（韌體要先解密，wInd3x 已支援 nano 6 解密與 CFW），或在實機用 wInd3x 載入的小程式讀 SoC 的 chip-id 與時鐘閘暫存器（唯讀，且地址要先對過；專案筆記警告對外設範圍盲讀會 data abort）。這兩條都沒做。
2. **WO-G2 的輸出路徑要保留兩種像素格式**：預設 RGB565（實機 framebuffer 與面板 `0x55`）；若之後證明 SoC 能掃描 24 bpp 再加。
3. 不要把 nano 7（S5L8740，Cortex-A5）的 `CLCD PL110` 模型當成 nano 6 的證據：專案的 LESSONS 裡 PL110 與 MIPI DSI 暫存器模擬屬於 NanoEmu 的 nano 7 機型。

- 圖形熱點（CoreGraphics `argb32_sample_*`、`resample_*`、vImage）佔開機動態指令約 7%，裡面有 NEON 與 d16–d31；這些走替換（SIMDe 的 NEON C 實作或手寫 ARMv6 SIMD：`uqadd8`、`uhadd8` 等 ARMv6 媒體指令）。

## 9. 記憶體（第 9 項）

量到的數字：libc 閉包 724 個翻譯函式，原碼 158,108 bytes → 翻譯碼 276,952 bytes（×1.75）；libz ×1.96。全 cache 的 `__TEXT` 約 175 MB（2.2.2 選定映像 UIKit 就 9.75 MB），64 MiB RAM 顯然不能全部常駐，所以：

1. **只翻譯會用到的**：閉包從 launchd／Carousel／app 主程式與實際用到的 cache 函式出發；NanoEmu 熱點（E-06）顯示一次開機只執行 37,086 個 cache 函式（全 cache 95.9 萬個）。
2. **檔案映射 + 依需分頁**：翻譯碼放在獨立檔（`__NT_TEXT`，唯讀、可丟棄），由核心像一般 Mach-O text 一樣 mmap，缺頁時從快閃讀回；不寫 swap。
3. **跨行程共用**：cache 與翻譯碼都是唯讀共享映射，所有行程共用同一份實體頁（與 shared region 相同機制）。
4. **LZ4 壓縮**：翻譯碼檔以 4 KiB 頁為單位 LZ4 壓縮，核心缺頁時解壓（類似 XNU 的 compressor，但只對唯讀碼）。用在快閃空間緊的時候；時間成本要在真機量。
5. **熱函式替換**：SHA-1 登記讓少數熱點用更小、更快的手寫碼取代，也讓不同版本共用。
6. 冷碼排序：依熱點次數把熱函式排在一起，減少工作集頁數。

以上 2–6 是設計，未實作。
