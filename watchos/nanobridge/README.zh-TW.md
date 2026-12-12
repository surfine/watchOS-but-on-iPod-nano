# NanoBridge

NanoBridge 收的是支援 watchOS 主線的幾條支線：可重現的基線、預編譯著色器，以及 watchOS 4.3.2 的第一批核心工作。這裡只放修補和量測工具，執行日誌留在作者本機。

下面的數字都來自 NanoEmu、QEMU 或 Unicorn，沒有一項是在真 iPod 上量的。

## nb06-w432：watchOS 4.3.2 的核心工作

watchOS 4.3.2 在 nano 7 上還進不到介面。NanoBridge 找出它向核心要、而 nano 核心沒提供的頭三樣東西，並補上了：

| 修補 | 補了什麼 |
| --- | --- |
| `nb06-0001` | Mach trap 43，`mach_generate_activity_id` |
| `nb06-0002` | `proc_pidinfo` flavor 22，`PROC_PIDREGIONPATHINFO2` |
| `nb06-0003` | Mach trap 50，special reply port 與 `MACH_RCV_SYNC_WAIT` |
| `nb06-0004` | 四張 1 KB 的 L2 頁表共用一個 4 KB 頁 |
| `nb06-0005` | 共享區改走 `pmap_nest`。沒做完，已暫停 |

套上 0001 到 0003 後，`tests/nb06_probe.c` 的系統呼叫探針從 21 項過 3 項，變成 33 項全過。介面還是沒出來。接著量到頁表吃掉 wired 記憶體的 54%，開機時約 19 MB，原因是每個 1 MB 區段都拿一整個 4 KB 頁來放 1 KB 的頁表。

`nb06-0004` 修的就是這個。4.3.2 的頁表從 4,947 頁降到 3,541 頁；watchOS 2.2.2 的頁表少 37%，wired 記憶體少約 2.5 MB。它已收進 watchOS 2.2.2 的預設核心，就是 `watchos/patches/0028-nb06-pmap-l2-share.patch`，用開機參數 `nb06_l2s=1` 開啟。

`patches/diag/` 是只印計數器的診斷修補。

## nb05-shader-aot：預編譯著色器

watchOS 2.2.2 的錶面會在開機時編譯 GLSL 著色器。這些工具改在 Mac 上先編好，存成 NGSB 檔，隨圖形函式庫一起放進映像。載入端是主樹的 `watchos/nanogles/sw/ngsl_cache.c`。

| 項目 | 原本 | 用 NGSB |
| --- | --- | --- |
| 開機時編譯著色器（157 次，模擬器） | 3,545 ms | 53 ms |
| 每個著色器常駐記憶體（Mac） | 1,960 bytes | 192 bytes |

結果和開機時現編逐位元相同。`tools/ngsl_native.c` 更進一步，把著色器轉成原生 ARM 碼，整體模擬指令少 3.99 倍。但在模擬器裡量不出原生碼帶來的幀率提升，所以沒有採用。

`tools/build_corpus.py` 從你自己的 watchOS shared cache 收集著色器，路徑用 `NT_DSC` 指定。這個 repo 不附 Apple 的著色器原始碼。格式說明在 `FORMAT.md` 和 `CACHE-KEY.md`。

## nb00-baseline：可重現的執行

`tools/` 用一組固定的輸入開機，照腳本操作模擬器，並記錄每次執行到了哪個狀態：開機、App 格狀畫面、設定等等。`compare_builds.py` 在同一個腳本上比較兩個建置。用這套工具，watchOS 2.1 和 2.2.2 不論用凍結輸入還是重建的輸入，都走到了設定裡的「一般」。

## 建置

`nb06-w432/build-kernel.sh` 需要把 `SRC` 設成 repo 根目錄。`tests/build-probe.sh` 需要把 `LD` 設成 `watchos/rebuild/01-build-core.sh` 建出來的 `arm-apple-darwin11-ld`。
