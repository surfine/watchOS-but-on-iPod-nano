# prep_photos.py — Mac 端照片縮圖準備工具

把一個資料夾裡的照片轉成 watchOS 錶端能匯入的 JPEG，並產出 `manifest.json⟧。

**只做 Mac 端轉換**：不推送、不碰裝置、不讀「照片」App 圖庫。所有輸出都寫在
`--out⟧ 指定的資料夾裡。

規格來源：`src/watchos/nanogles/docs/prep/photos-research.md⟧ 第 4 節與第 5 節第 1 點
（JPEG、長邊 ≤ 480 px、品質約 0.8、單檔 ≤ 約 150 KB、檔名是內容雜湊轉出的 UUID）。

---

## 需求

- macOS（用到內建的 `/usr/bin/sips⟧；本工具在 macOS 27.2.1 / sips-316 上實測）
- Python 3（只用標準函式庫，**不需** Pillow 等第三方套件，也不需要 pip 安裝任何東西）

## 用法

    python3 prep_photos.py --in SRC_DIR --out OUT_DIR [--long-edge 480] [--quality 80] [--max-bytes 153600]

| 參數 | 預設 | 說明 |
| --- | --- | --- |
| `--in⟧ | 必填 | 來源資料夾（遞迴掃描） |
| `--out⟧ | 必填 | 輸出資料夾（不存在會建立） |
| `--long-edge⟧ | 480 | 輸出長邊上限（px）。來源長邊小於此值時**不放大** |
| `--quality⟧ | 80 | 起始 JPEG 品質（ImageIO `formatOptions⟧），範圍會被限制在 40–100 |
| `--max-bytes⟧ | 153600 | 單檔大小上限（bytes，約 150 KB） |

範例：

    python3 prep_photos.py --in ~/Desktop/inbox --out ~/Desktop/watch-jpegs

## 輸出

    OUT_DIR/
      ├── 3f2a...-....-....-....-............jpg   每張來源一個檔
      └── manifest.json

### 檔名演算法（冪等）

輸出檔名 = 來源檔**內容** sha256 轉出的 UUID 字串 + `.jpg⟧：

1. `b = sha256(來源檔位元組).digest()[:16]⟧
2. `b[6] = (b[6] & 0x0F) | 0x50⟧ → version = 5
3. `b[8] = (b[8] & 0x3F) | 0x80⟧ → variant = RFC 4122
4. 以標準 `8-4-4-4-12⟧ 十六進位字串輸出

同一份來源內容（不管放在哪個路徑、什麼檔名）永遠得到同一個檔名，所以重跑不會產生
重複檔；同一張照片在來源資料夾裡被改名或搬位也不影響。

> 註：這是「把 sha256 前 16 bytes 標成 v5 版式」的 UUID，**不是** RFC 4122 v5 的
> namespace-based 命名（沒有拿 sha1 去 hash）。版式符合 v5 規則（version nibble = 5、
> variant = RFC 4122），這樣匯入端可以把它當一般 UUID 字串處理。

### `manifest.json⟧

頂層：

| 欄位 | 說明 |
| --- | --- |
| `schema_version⟧ | 目前為 `1⟧ |
| `generated_at⟧ | 產生時間（ISO 8601，含時區） |
| `source_dir⟧ / `output_dir⟧ | 絕對路徑 |
| `settings⟧ | 本次使用的 `long_edge⟧ / `quality⟧ / `max_bytes⟧ / `min_quality⟧ / `quality_step⟧ |
| `items⟧ | 成功轉換的檔案（下方欄位） |
| `skipped⟧ | 被略過的檔案：`{source, reason}⟧ |

`items[]⟧ 每筆：

| 欄位 | 型別 | 說明 |
| --- | --- | --- |
| `source⟧ | string | 來源相對路徑（相對於 `--in⟧，用 `/⟧ 分隔） |
| `source_format⟧ | string | 由檔頭判斷的來源格式（jpeg/png/heif/tiff/gif/bmp/webp） |
| `output⟧ | string | 輸出檔名（UUID + `.jpg⟧） |
| `width⟧ / `height⟧ | int | 輸出尺寸（px） |
| `bytes⟧ | int | 輸出檔案大小 |
| `quality⟧ | int | 最終採用的品質值 |
| `sha256⟧ | string | 輸出檔的 sha256（十六進位） |
| `captured_at⟧ | string \| null | 拍攝時間（ISO 8601）；讀不到為 `null⟧ |
| `captured_at_source⟧ | string \| null | `exif⟧ / `mdls⟧ / `null⟧，說明拍攝時間從哪來 |
| `exif_orientation⟧ | int | 來源檔的 EXIF Orientation（沒有則為 1） |
| `transform⟧ | string[] | 實際施加的變換，例如 `["rotate-90cw"]⟧、`["flip-vertical","rotate-90cw"]⟧ |
| `source_width⟧ / `source_height⟧ | int | 來源尺寸（未套用方向） |
| `attempts⟧ | object[] | 每次品質嘗試的 `{quality, bytes}⟧ |
| `unchanged⟧ | bool | 輸出檔已存在且內容相同（本次沒有覆寫） |
| `warnings⟧ | string[] | 非致命的注意事項 |

---

## 處理流程（每一張來源檔）

1. **判斷是不是圖片**：看檔頭 magic（JPEG/PNG/TIFF/GIF/BMP/WebP/HEIF-family），
   不是圖片就略過並在 `skipped⟧ 記錄「不是圖片（檔頭判斷）」。
2. **讀 EXIF**：自己用標準函式庫解析 JPEG 的 APP1/Exif（也支援 PNG 的 `eXIf⟧ chunk），
   取 `Orientation⟧ 與 `DateTimeOriginal⟧。
3. **套用方向**（見下方 sips 實測）：`sips⟧ 本身**不會**套用 EXIF 方向，所以工具
   自己把方向換成等效的 `sips -f⟧（鏡射）與 `sips -r⟧（順時針旋轉）實際轉到像素上。
   方向對照表：

   | Orientation | 意義 | 工具的作法 |
   | --- | --- | --- |
   | 1 | 原樣 | 不動 |
   | 2 | 左右鏡射 | `-f horizontal⟧ |
   | 3 | 旋轉 180° | `-r 180⟧ |
   | 4 | 上下鏡射 | `-f vertical⟧ |
   | 5 | 沿主對角線轉置 | `-f vertical⟧ 然後 `-r 90⟧ |
   | 6 | 順時針 90° | `-r 90⟧ |
   | 7 | 沿副對角線轉置 | `-f horizontal⟧ 然後 `-r 90⟧ |
   | 8 | 逆時針 90° | `-r 270⟧ |

   方向套用完（像素已經轉好）後，輸出 JPEG 的 EXIF `Orientation⟧ 會被改寫回 `1⟧，
   否則顯示端會再轉一次。
4. **縮放**：轉成 JPEG 的同時用 `sips -Z <long-edge>⟧ 縮小。只有在**來源長邊 > 目標值**
   時才會縮（`sips -Z⟧ 會把小圖放大，見實測結論）。
5. **品質與大小**：用 `sips -s formatOptions <quality>⟧ 編碼。若輸出大於 `--max-bytes⟧，
   就把品質降 10 重試（序列：80 → 70 → 60 → 50 → 40）。降到 40 仍然過大就**略過**，
   在 `skipped⟧ 記錄「品質降到 40 仍超過 --max-bytes（N bytes）」。
6. **寫檔**：輸出到 `OUT_DIR/<uuid>.jpg⟧；若同名檔已存在且內容相同則不覆寫
   （`unchanged: true⟧）。
7. **寫 manifest**（`OUT_DIR/manifest.json⟧）。

---

## sips 實測結論（macOS 27.2.1，`sips-316⟧）

以下都是本機實測結果，不是推測：

1. **`sips -g all⟧ 不會列出 EXIF 的 `Orientation⟧ 與 `DateTimeOriginal⟧**。它只會列出
   `pixelWidth/pixelHeight/typeIdentifier/format/formatOptions/dpi*/samplesPerPixel/
   bitsPerSample/hasAlpha/space/profile⟧。所以拍攝時間與方向不能靠 `sips -g⟧ 讀。
2. **`sips⟧ 轉檔與縮放完全不會套用 EXIF 方向**。一張「儲存尺寸 480x360、Orientation=6」
   的 JPEG，經 `sips -s format jpeg -Z 480⟧ 後仍是 480x360（顯示方向沒有被套用）。
   → 工具必須自己轉像素，並把輸出的 Orientation 重設為 1。
3. **`sips -r⟧ 是順時針**（`-r 90⟧ 把原本的上列變成右欄），**`-f⟧ 是鏡射**
   （`-f vertical⟧ = 上下鏡射、`-f horizontal⟧ = 左右鏡射）。用 2x2 四色圖轉 BMP 逐像素
   比對確認過（測試第 10 組會重跑這個驗證）。
4. **`sips -Z⟧ 會放大**：100x75 的圖經 `-Z 480⟧ 變成 480x360。→ 工具只在來源長邊
   超標時才加 `-Z⟧，小圖保持原尺寸。
5. **`sips -r⟧ 與 `-Z⟧ 在同一個指令裡是「先旋轉再縮」**（與分成兩個指令結果相同），
   所以鏡射（`-f⟧）與旋轉（`-r⟧）的先後順序無法靠同一個指令控制，工具改用兩次呼叫：
   先 `-f⟧ 鏡射（保留來源格式，不會多做一次 JPEG 重編碼），再 `-r⟧ 旋轉 + `-Z⟧ 縮放。
6. **輸出會保留 EXIF**：`DateTimeOriginal⟧ 會被保留在輸出 JPEG 裡；但
   `Orientation⟧ 也會被原樣帶過去，所以一定要自行改寫回 1。
7. **`sips⟧ 寫出的 EXIF 是大端（`MM⟧）**，讀寫都要依檔案的位元組序處理。
8. **`sips --deleteTag 0x0112⟧ 無法使用**（實測輸出 `Error: Cannot do --deleteTag on
   file⟧ / `Error 13: an unknown error occurred⟧）。→ 工具自己就地改寫 EXIF 裡
   Orientation 標籤的 4 個位元組（等長修改，不會破壞檔案結構）。
9. **`-s formatOptions⟧ 會影響檔案大小**，但它是 ImageIO 的參數，不是 JPEG 標準的
   品質因子。實測（4000x3000 漸層，縮到 480x360）：q95 = 100,889 bytes、q80 = 81,377、
   q70 = 70,750、q60 = 57,834、q50 = 46,342、q40 = 37,208 bytes。
10. **HEIC 可讀可寫**：`sips --formats⟧ 顯示 `public.heic⟧ 為 Writable，所以 HEIC 來源
    直接交給 `sips⟧ 轉成 JPEG 即可（本工具的測試就用 `sips⟧ 產生 HEIC 來驗證）。
11. **PNG 的 alpha 在轉 JPEG 時會被丟掉**（`hasAlpha: no⟧），透明區域會被壓成背景色。
12. **`mdls -raw -name kMDItemContentCreationDate⟧ 回報的是檔案時間**，不是
    EXIF `DateTimeOriginal⟧（在本機對一般檔案實測如此；Spotlight 對相機照片常回報
    EXIF 值，但本機沒有真實相機照片可驗證）。→ 拍攝時間以自寫的 EXIF 解析為主，
    `mdls⟧ 僅作備援，並在 manifest 用 `captured_at_source⟧ 標明來源。

---

## 測試

    bash tests/run.sh

`tests/run.sh⟧ 會自己產生所有測試圖（純色、漸層、4000x3000、直式、小圖、雜訊圖、
HEIC、帶 EXIF Orientation 的 JPEG、非圖片檔），**完全不使用使用者的照片**，
跑完會把暫存目錄刪掉。檢查項目：

1. `manifest.json⟧ 頂層與 item 必要欄位齊全、型別正確
2. 所有輸出長邊 ≤ `--long-edge⟧、大小 ≤ `--max-bytes⟧，且與 manifest 記錄一致
3. 檔名 = sha256(來源內容) 轉出的 UUID；重跑檔名集合與位元組完全相同（冪等）
4. `sha256⟧ / 尺寸 / 拍攝時間 / 子目錄相對路徑正確
5. 非圖片檔被略過並記錄原因，且不會產生輸出檔
6. EXIF 方向：`Orientation=6⟧（橫 480x360）→ 輸出 360x480；`=8⟧ → 360x480；
   `=1⟧ → 480x360；所有輸出的 Orientation 都是 1
7. 小圖不會被放大（120x90 保持 120x90）
8. 超過大小上限時品質會逐步下降（實測 80→70→60→50），最後大小符合上限
9. 品質降到 40 仍過大 → 略過並在 manifest 記錄原因
10. `sips⟧ 的旋轉/鏡射語意（逐像素比對 2x2 四色圖轉出的 BMP），
    確認方向對照表與 EXIF 定義一致

---

## 未解問題

1. **`sips -g⟧ / `mdls⟧ 讀不到 EXIF 拍攝時間**：實測 `sips -g all⟧ 完全不列
   `DateTimeOriginal⟧，`mdls⟧ 只給檔案時間。工單建議的兩個工具都不足以取得真正的
   拍攝時間，所以工具改用自寫的 EXIF 解析（標準函式庫）取得，`mdls⟧ 降為備援。
   這是與工單字面敘述的差異，特此記錄。
2. **錶端對 JPEG 的實際要求未驗證**：長邊 480、品質 0.8、150 KB 上限是照
   `photos-research.md⟧ 的建議值實作；錶端匯入器（`PHAssetCreationRequest⟧）對尺寸、
   EXIF、色彩描述檔的實際接受度屬於下一階段工單，本工具未做端對端驗證。
3. **真實 iPhone HEIC 未驗證**：測試用的 HEIC 是 `sips⟧ 自己產生的；含 HDR /
   10-bit / Live Photo 的真實 HEIC 是否會被 `sips⟧ 正確轉檔未驗證。
4. **鏡射方向的顯示結果未驗證**：Orientation 2/4/5/7 只做到像素層級的驗證
   （工具用 `-f⟧ + `-r⟧ 合成），沒有在真實相機照片上確認觀看方向正確。
5. **動態 GIF / 多頁 TIFF 只取第一幀**：`sips⟧ 對動畫 GIF 的行為未實測，工具沒有
   特別處理，輸出是靜態 JPEG。
6. **`captured_at⟧ 的時區**：EXIF 的 `DateTimeOriginal⟧ 沒有時區資訊，工具視為本地
   時間（無時區後綴）；`mdls⟧ 備援值則帶系統時區。
7. **輸出目錄若在來源目錄內**：工具會在掃描時跳過輸出目錄本身，避免把上一輪輸出
   再當成來源；但 `manifest.json⟧ 本身仍會被視為非圖片而記錄在 `skipped⟧。
8. **尚未提供「刪除輸出目錄既有檔案」或「只重做部分來源」的模式**：目前每輪都會
   重跑整個來源目錄（靠內容雜湊保證冪等）。

## 限制

- 只新增 `src/watchos/hostsync/photos/⟧ 底下的檔案；不改任何既有檔案。
- 不安裝任何軟體或套件；不 commit、不 push。
- 不讀「照片」App 圖庫、不連接裝置、不推送資料。
