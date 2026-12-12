# ADR 0005：真實容量回報與 Jetsam 預算

- 狀態：已採納（設計與 patch；執行驗證待 NanoEmu）
- 日期：2026-12-12
- 證據：`docs/AUDIT-n31_zpager.md` F6、`results/lifecycle/jetsam-w222.tsv`、`docs/T11-LIFECYCLE.md`

## 背景

- n31_zpager 的 `dp_pages_free` 是假常數；slab 頁取自 `vm_page_grab`，核心的計數看不到。19 次開機碰到上限，其中 15 次 free 停在 95–99 頁，但 jetsam 沒有動作。
- 2.2.2 映像的 jetsam 設定是給 512 MB 的手錶寫的：Carousel 上限 200 MB，比整台 nano 的 RAM 還大。目前核心日誌裡大多數 daemon 在 band 3、上限 −1，plist 的優先級沒有套上。

## 決定

1. 壓縮池回報真實數字：`pool_pages + meta_pages` 計入 wired，剩餘可用 = `max_pool_pages − 已用`。沒有假空間。
2. 池剩餘 < 5% 或存入失敗率 > 10% 時，發出記憶體壓力通知（等同 `kVMPressureWarning`）；仍失敗就讓 jetsam 依第 3 點殺行程。不擴大池、不關 jetsam、不假造 free 數。
3. 殺誰：照 nano 7 已實測的做法（`nano7-watchos/src/watchos/patches/0017-n31-memorystatus-pressure.patch`，`nanogles/docs/MEMORY-PLAN.md` nglr49–50），只殺登記了 idle-exit dirty tracking 而且目前 clean 的程式，並保護 launchd、backboardd、Carousel、mediaserverd、assertiond 等。實測 launchd 給幾乎所有常駐程式 band 3，所以 band 不能用來挑受害者。
4. 記憶體上限：plist 的上限是給 512 MB 手錶的，`T11-LIFECYCLE.md` 有縮放草案。這一項仍是提案，要等 0017 的 `[N31-SPJ]` 量到實際上限後再定。

## 與 nano 7 現有工作的關係

0017 已經做了壓力等級、`EVFILT_MEMORYSTATUS` 與核心 jetsam，NanoVM 不重做。0017 用 `stored / 12286` 當「壓縮池用量」。這只算 entry，不算池頁數。套上 NanoVM patch 0001 後，可以改用 `100 − headroom × 100 / max_pool_pages`，也就是池頁的真實用量，兩個取較大者。0001 不改 `n31_zpager_get_stats` 的欄位順序、`stored` 的意義和 `n31_zpager_can_compress()` 的介面，所以 0017 不必改也能一起編譯（`results/patch/kbuild-0001.txt`）。

## 證偽

NanoEmu 記憶體壓力腳本：受保護行程被殺，或音訊欠載 > 0，就算設計失敗，回頭調 band 與上限。
