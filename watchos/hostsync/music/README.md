# prep_music.py — Mac 端音樂準備工具

把一個資料夾裡的音樂整理成 watchOS 錶端能播放的檔案與 `manifest.json`。

**只做 Mac 端準備**：不推送、不碰裝置、不讀「音樂」App 資料庫。所有輸出都寫在
`--out` 指定的資料夾裡。

規格來源：工單 `src/watchos/nanogles/docs/prep/workorders/WO-MiniMax-music-prep.md`。
寫法與結構參考同層已驗收的 `src/watchos/hostsync/photos/`。

---

## 需求

- macOS（本工具在 macOS 27.2.1 上實測）
- Python 3（只用標準函式庫，**不需**任何第三方套件，也不需要 pip 安裝任何東西）
- 本機 ffmpeg / ffprobe：寫死 `/opt/homebrew/bin/ffmpeg` 與 `/opt/homebrew/bin/ffprobe`
  （實測版本 ffmpeg 9.0.2）

## 用法

    python3 prep_music.py --in SRC_DIR --out OUT_DIR [--aac-kbps 192] [--fixed-time]

| 參數 | 預設 | 說明 |
| --- | --- | --- |
| `--in` | 必填 | 來源資料夾（遞迴掃描） |
| `--out` | 必填 | 輸出資料夾（不存在會建立） |
| `--aac-kbps` | 192 | 轉 AAC-LC 時的位元率（kbps） |
| `--fixed-time` | 關 | 把 manifest 的 `generated_at` 固定成 `1970-01-01T00:00:00+00:00`，讓 manifest 逐位元可重現 |

範例：

    python3 prep_music.py --in ~/Music/inbox --out ~/Desktop/watch-music --fixed-time

## 輸出

    OUT_DIR/
      ├── 3f2a...-....-....-....-............mp3   原樣複製的檔（副檔名同來源）
      ├── 9ceb...-....-....-....-............m4a   轉檔後的 AAC-LC
      ├── art/
      │     └── <sha256>.jpg                      內嵌封面，長邊 240 px，同一張只存一份
      └── manifest.json

### 檔名演算法（冪等）

輸出檔名 = 來源檔**內容** sha256 轉出的 UUID 字串 + 副檔名：

1. `b = sha256(來源檔位元組).digest()[:16]`
2. `b[6] = (b[6] & 0x0F) | 0x50` → version = 5
3. `b[8] = (b[8] & 0x3F) | 0x80` → variant = RFC 4122
4. 以標準 `8-4-4-4-12` 十六進位字串輸出

副檔名：原樣複製的檔用**來源副檔名**；轉檔的檔一律 `.m4a`（見「未解問題」第 2 點）。

同一份來源內容（不管放在哪個路徑、什麼檔名）永遠得到同一個檔名，所以重跑不會產生
重複檔；內容相同的輸出若已存在就不覆寫。

> 註：這是「把 sha256 前 16 bytes 標成 v5 版式」的 UUID，**不是** RFC 4122 v5 的
> namespace-based 命名（沒有拿 sha1 去 hash），與 `prep_photos.py` 相同。

### `manifest.json`

頂層：

| 欄位 | 說明 |
| --- | --- |
| `schema_version` | 目前為 `1` |
| `generated_at` | 產生時間（ISO 8601）；有 `--fixed-time` 時固定為 `1970-01-01T00:00:00+00:00` |
| `source_dir` / `output_dir` | 絕對路徑 |
| `settings` | 本次使用的 `aac_kbps` / `art_long_edge` / `fixed_time` |
| `items` | 成功處理的檔案（已依專輯與曲序排序） |
| `skipped` | 被略過的檔案：`{source, reason}` |

`items[]` 每筆：

| 欄位 | 型別 | 說明 |
| --- | --- | --- |
| `source` | string | 來源相對路徑（相對於 `--in`，用 `/` 分隔） |
| `action` | string | `copy`（原樣複製）或 `transcode`（轉 AAC-LC） |
| `action_reason` | string | 判斷依據，例如 `MP3`、`AAC-LC`、`codec=flac` |
| `title` / `artist` / `album` / `album_artist` / `genre` | string \| null | 標籤；沒有就是 `null`（**不從檔名猜**） |
| `track` / `disc` / `year` | int \| null | `"3/12"` 取 `3`；`year` 取 `year` 標籤或 `date` 前 4 碼 |
| `duration_ms` | int \| null | 長度（毫秒） |
| `codec` / `profile` | string \| null | **輸出檔**的音訊 codec 與 profile |
| `sample_rate` / `channels` | int \| null | **輸出檔**的取樣率與聲道數 |
| `bitrate` | int \| null | **輸出檔**的 `format.bit_rate` |
| `output` | string | 輸出檔名 |
| `art` | string \| null | 封面相對路徑（`art/<sha256>.jpg`）；沒有內嵌封面為 `null` |
| `sha256` | string | 輸出檔的 sha256（十六進位） |
| `bytes` | int | 輸出檔大小 |
| `warnings` | string[] | 非致命的注意事項 |

---

## 處理流程（每一個來源檔）

1. **ffprobe 讀檔**：讀不了（不是音訊、檔案損毀…）就略過，記錄原因。
2. **DRM 檢查**：codec 名稱為 `drms` / `drmi` / `drmx`、標籤鍵名含 `drm` / `encrypt` /
   `protect`、或 ffprobe 訊息含 `drm` / `encrypted` / `protection` 就略過。
   （本機沒有 DRM 樣本，見「未解問題」第 6 點。）
3. **沒有音訊軌**就略過；多條音訊軌只處理第 1 軌並記在 `warnings`。
4. **決定動作**：

   | 條件 | 動作 |
   | --- | --- |
   | 音訊 codec = `mp3`，且副檔名是 `.mp3` / `.m4a` / `.aac` | 原樣複製 |
   | 音訊 codec = `aac` 且 ffprobe `profile` = `LC`，且副檔名是 `.m4a` / `.aac` | 原樣複製 |
   | 其他（FLAC、WAV、ALAC、Opus、HE-AAC…） | 轉 AAC-LC `.m4a` |

5. **轉檔**（只有 `transcode`）：`ffmpeg -map 0:<音訊軌> -c:a aac -profile:a aac_low
   -b:a <kbps>k`，取樣率 44.1 / 48 kHz 維持原值，其餘加 `-ar 44100`；聲道數 > 2 加
   `-ac 2`。標籤用 `-map_metadata 0` 帶過去，並加 `-fflags +bitexact -flags:a +bitexact`
   讓輸出位元組可重現。**輸出不內嵌封面**（封面另存 `art/`）。
6. **封面**：找 `disposition.attached_pic = 1` 的影像軌，用 ffmpeg 抽成 JPEG
   （`-q:v 3`）。來源長邊 > 240 px 才加
   `scale=240:240:force_original_aspect_ratio=decrease`；檔名是**輸出 JPEG 內容**的
   sha256，所以同一張封面只會存一份。
7. **寫檔**：輸出到 `OUT_DIR/<uuid><ext>`；同名檔已存在且內容相同就不覆寫。
8. **排序與寫 manifest**：`items` 依 `album` → `disc` → `track` → `title` → `source`
   排序（缺值排最後），JSON 以固定欄位順序、`indent=2`、結尾換行寫出。

---

## ffmpeg / ffprobe 實測結論（本機 ffmpeg 9.0.2）

1. **內建 AAC 編碼器不支援 HE-AAC**：`-profile:a aac_he` 會失敗並印
   `Profile not supported!`。所以測試無法在本機合成 HE-AAC 樣本（見「未解問題」第 7 點）。
2. **`scale=...:force_original_aspect_ratio=decrease` 會放大**：100x80 的圖經
   `scale=240:240:force_original_aspect_ratio=decrease` 變成 240x192。→ 工具只在來源長邊
   真的超過 240 px 時才加 scale。
3. **多聲道要自己降**：不加 `-ac` 時，6 聲道來源轉出的 AAC 仍是 6 聲道。
4. **`-fflags +bitexact` 讓輸出可重現**：同一份來源連轉兩次 sha256 相同，且不會寫入
   `encoder=Lavf…` 這類版本標籤。
5. **ffprobe 對非音訊檔**：exit code 非 0，stderr 為
   `<路徑>: Invalid data found when processing input`；對隨機位元組的 `.m4a` 會是
   `moov atom not found`。
6. **ffprobe / ffmpeg 的訊息不可直接寫進 manifest**：會帶 `@ 0x7f…` 這種每次都不同的
   記憶體位址，訊息行的順序也不固定。→ 工具把位址換成 `0xXXXX`、去重並排序後才寫進
   `skipped.reason`（`reason_text()`）。
7. **profile 判斷**：ADTS `.aac` 與 `.m4a` 的 AAC-LC 都回報 `profile: "LC"`；ALAC 回報
   `codec_name: alac`、沒有 `profile`。
8. **MP3 內嵌封面**：ffprobe 會把它列成 `codec_type: video`、`disposition.attached_pic: 1`
   的串流，可直接 `-map 0:<index>` 抽出。

---

## 測試

    bash tests/run.sh

`tests/run.sh` 用 ffmpeg 的 `sine` 合成測試曲、`color` 合成測試封面，並用 `-metadata`
寫標籤、`-map 1:v -disposition:v attached_pic` 嵌封面，**完全不使用使用者的音樂**，
跑完會把暫存目錄刪掉。檢查項目（`tests/check.py`，共 111 項）：

1. manifest 頂層與每個 item 的必要欄位齊全；sha256、檔案大小、檔名規則正確
2. MP3 與 AAC-LC `.m4a` 原樣複製（輸出 sha256 與來源相同、保留原副檔名）
3. FLAC / WAV / ALAC 轉成 AAC-LC `.m4a`；96 kHz → 44.1 kHz、44.1 kHz 維持、6 聲道 → 2 聲道
4. 缺標籤的檔案所有標籤欄位都是 `null`（title 沒有從檔名猜出來）；部分標籤正確
5. 兩首共用同一張封面只存一份；400x300 → 240x180；100x80 的小封面不被放大；art 檔名 = 內容 sha256
6. 非音訊檔（`.txt`、`.md`、讀不了的 `.m4a`）被略過並記錄原因，且沒有輸出檔
7. 排序符合「專輯 → disc → track → title」
8. 重跑同一個輸出目錄：manifest 逐位元相同；跑到另一個目錄：items / skipped / 輸出位元組相同
9. `--aac-kbps 128` 會改變轉檔結果，但不影響原樣複製的檔案

---

## 未解問題

1. **`--fixed-time` 的語意工單沒定義**：工單只在「依專輯與曲序排序輸出，確保 manifest
   逐位元可重現（`--fixed-time`）」一句話裡提到它，也沒列在指令規格裡。本實作把它做成
   開關：固定 `generated_at` 為 `1970-01-01T00:00:00+00:00`。不帶這個參數時，manifest
   只有 `generated_at` 一欄不同。**如果原本指的是別的意思（例如 ffmpeg 的某個旗標），需要
   工單澄清後再改。**
2. **轉檔輸出的副檔名**：工單寫「UUID＋原副檔名」，但轉檔輸出是 AAC-LC `.m4a`。本實作是
   原樣複製才用來源副檔名、轉檔一律 `.m4a`。若錶端匯入端需要別的命名規則要再調整。
3. **`art/<sha>.jpg` 的 sha 來源沒定義**：本實作用**輸出 JPEG** 內容的 sha256，所以同一張
   封面只存一份；但同一張圖若在兩首歌裡以不同格式內嵌（PNG vs JPEG）會存成兩份。
4. **封面「縮成長邊 240 px」遇到小圖**：來源長邊小於 240 px 時本實作**不放大**（實測 ffmpeg
   的 scale 會放大）。若要強制放大到 240 需要工單確認。
5. **轉檔輸出沒有內嵌封面**：工單只說抽出封面存 `art/`，沒說轉檔後的檔案要不要把封面嵌回去。
   本實作不嵌（只保留標籤）。錶端是否需要內嵌封面未定義。
6. **DRM 判斷沒有樣本可驗證**：本機沒有受 DRM 保護的檔案。判斷只看 codec 名稱
   （`drms`/`drmi`/`drmx`）、標籤鍵名、與 ffprobe 訊息；多數受保護檔可能直接 ffprobe 失敗
   而以「讀不了」略過。可能有漏判或誤判（例如一般檔案剛好有含 `drm` 的標籤鍵）。
7. **HE-AAC 沒有實測**：本機 ffmpeg 的內建 AAC 編碼器無法產生 HE-AAC，所以「HE-AAC 要轉成
   AAC-LC」這條只靠 ffprobe 的 `profile` 欄位判斷，測試沒有涵蓋。
8. **多音訊軌**：只處理第 1 軌；原樣複製的檔案會連同其他軌一起複製。
9. **`year` 的來源**：優先 `year` 標籤，其次 `date` 的前 4 碼；`originaldate` 等其他日期
   標籤沒有採用。
10. **`track` / `disc` 只取數字**：`"3/12"` 只記 `3`，總數（12）沒有記錄。
11. **`bitrate` 是 `format.bit_rate`**：含封面等非音訊軌的位元率，不是純音訊位元率。
12. **錶端實際需求未驗證**：AAC-LC、44.1 / 48 kHz、≤ 2 聲道、封面 240 px 這些數值都照工單
    實作；錶端播放器與匯入流程的實際接受度屬於後續工單，本工具沒有做端對端驗證。
13. **輸出目錄若在來源目錄內**：工具會在掃描時跳過輸出目錄本身，但 `manifest.json` 本身仍會
    被當成來源、以「ffprobe 讀不了」記在 `skipped`。
14. **沒有「刪除輸出目錄既有檔案」或「只重做部分來源」的模式**：每輪都重跑整個來源目錄
    （靠內容雜湊保證冪等）。
15. **「逐位元可重現」的範圍**：manifest 內含 `source_dir` / `output_dir` 絕對路徑，所以逐位元
    相同是指**同一組路徑重跑**；換輸出目錄時 `items` 與 `skipped` 相同，頂層兩個路徑欄位不同。

---

## 限制

- 只新增 `src/watchos/hostsync/music/` 底下的檔案；不改任何既有檔案。
- 不安裝任何軟體或套件；不 commit、不 push。
- 不讀「音樂」App 資料庫、不連接裝置、不推送資料。
