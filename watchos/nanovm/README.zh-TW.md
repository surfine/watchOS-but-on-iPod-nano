# NanoVM

NanoVM 是 iPod nano 7 上 watchOS 的記憶體工作。nano 7 有 64 MB RAM，核心分給系統的約 55.8 MiB。NanoVM 量測這些記憶體用到哪裡，並嘗試修改核心的壓縮記憶體分頁器（`n31_zpager`）。

**這裡的修補都不在預設核心裡。** 這條線上真正收進核心的是頁表共用修補 `watchos/patches/0028-nb06-pmap-l2-share.patch`，它來自 NanoBridge。

## 量到了什麼

數字都來自 NanoEmu，不是真機。

- watchOS 2.2.2 閒置時，用最多記憶體的是 Carousel，18.1 MiB。約 17 MiB 可以丟掉再從磁碟讀回，約 19 MiB 可以壓縮。
- 修補 0001 把分頁器固定大小的 slab 換成 log 結構的記憶體池。用錄下來的軌跡模擬，池子小 19% 到 33%。在模擬器裡第一次試跑時，統計讀取的程式會 panic，已修好；修好的版本仍沒通過採用前要過的池子大小測試。
- 之後把 0001 拆成四項各自量，沒有一項能量到省下的頁數。同值頁免費存放只省約 20 頁，查表本身卻吃掉 12 頁。把壓縮頁上限提高到 3 KiB，系統約 290 秒後卡死。

所以預設仍用現有的壓縮器。修補留著，是因為 A/B 還沒跑完。

## 目錄

| 路徑 | 內容 |
| --- | --- |
| `patches/` | 核心修補 0001 到 0005，以及產生它們的腳本，見 `patches/README.md` |
| `src/nvm_zpool.c` | log 結構的記憶體池 |
| `src/probe/` | 印出 `[NVM]` 行的記憶體探針（修補 0002 與 0005） |
| `bench/` | 記憶體池與壓縮器的基準測試，Mac 與 ARM1176 各一套 |
| `tools/` | 把模擬器日誌整理成記憶體報告，並驅動 A/B |
| `docs/ADR/` | 設計決定，一個檔案一項 |
| `third_party/` | lz4（BSD-2-Clause）和 XNU 的 WKdm。minilzo 是 GPL，不附，見 `third_party/README.md` |

修補要套在這個 repo 的副本上，不要套在工作中的樹。`tools/nvm-drive.py` 和 `tools/nvm-queue.sh` 需要把 `N7_ROOT` 設成放這個 checkout（`src/`）和模擬器 `run/` 資料夾的上一層目錄。
