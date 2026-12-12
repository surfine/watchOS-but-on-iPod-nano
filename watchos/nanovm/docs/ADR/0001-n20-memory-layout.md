# ADR 0001：nano 6（N20）實體記憶體佈局不沿用 N31 的外部視窗

- 狀態：已採納（真機核對待驗）
- 日期：2026-12-12
- 相關：`docs/N20-MEMORY-MAP.md`、`docs/AUDIT-n31_zpager.md` F1

## 背景

nano 7 的 `n31_zpager.c` 把三塊 N31 外部 DRAM 視窗（`kExtWins`：0x0be68000+0x98000、0x0bf40000+0x80000、0x0bfc4000+0x3c000）當作額外 slab 來源。這些位址是 N31（S5L8740）RetailOS 佈局下量到的空閒區，不是硬體保證。

N20（S5L8723）的 SDRAM 是 0x08000000 起 64 MiB，出處是 freemyipod 的 N20 Linux 與 U-Boot device tree（副本在 `docs/research/n20/`）。N20 上沒有任何來源證明有同樣的空閒視窗。

## 決定

1. nano 6 版的 NanoVM 不含任何寫死的外部視窗。可用 RAM 只由 boot_args 的 `memSize` 與明確保留區決定。
2. 保留區由開機鏈寫入 boot_args，並在核心日誌印出：framebuffer 128 KiB、NLOG 64 KiB、handoff 16 KiB。總共給 XNU 約 63.8 MiB。
3. RetailOS 量到的 framebuffer 位址 0x089c0000 只在 RetailOS 執行時有效，不當作常數。

## 理由

在未證實的位址上寫資料，最壞情況會蓋掉 framebuffer 或開機鏈留下的資料。這種錯誤很難除錯，而且可能看起來像壓縮器的資料損壞。省下的約 1.2 MiB 不值得冒這個風險。

## 後果

- nano 6 少了 N31 那約 1.2 MiB 額外 slab。壓縮池全部從 `vm_page_grab` 取，並計入 `meta_pages`/`pool_pages`（見 ADR 0003）。
- 真機上要做一次只讀核對，清單在 `N20-MEMORY-MAP.md` §6：讀 SDRAM 大小暫存器、framebuffer 基底，不寫入。

## 證偽

若真機只讀核對發現 SDRAM 不是 64 MiB，或 framebuffer 落在保留區之外，就修改保留區並重新跑 T1 畫像。
