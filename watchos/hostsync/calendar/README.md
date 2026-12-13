# hostsync/calendar — Mac 端行事曆匯出工具

工單：`docs/prep/workorders/WO-MiniMax-cal-export.md`（WO-M3）
規格來源：`docs/prep/calendar-research.md` 第 4 節第 1 點（只做輸入 A：.ics 檔）。

把一或多個 `.ics` 檔整理成「每個日曆一個標準 .ics + manifest.json」的交換格式，
之後由 USB 推進錶端。**只做 Mac 端轉換**：不推送、不碰裝置、不展開重複事件。

## 用法

    python3 sync_calendar.py --in a.ics b.ics --out DIR \
        --from 2026-11-13 --to 2027-12-13 [--fixed-time 2026-01-01T00:00:00Z]

- `--in`：一或多個輸入 .ics 檔。
- `--out`：輸出目錄（不存在會建立）。
- `--from` / `--to`：時間窗，格式 `YYYY-MM-DD`。
- `--fixed-time`：固定 manifest 的產生時間（ISO 8601），讓測試可重現；不給則用現在的 UTC 時間。

退出碼：0 成功；2 輸入無法解析或參數不合法（錯誤訊息在 stderr）。

## 輸出

每個日曆一個 `.ics`（CRLF、依 RFC 5545 折行），加一個 `manifest.json`：

    {
      "generated_at": "2026-01-01T00:00:00Z",
      "window": { "from": "2026-11-13", "to": "2027-12-13" },
      "calendars": [
        {
          "name": "Work",
          "color": "#FF0000",
          "event_count": 2,
          "file": "Work.ics",
          "sha256": "…"
        }
      ]
    }

- `color` 來自 `X-APPLE-CALENDAR-COLOR`，沒有則為 `null`。
- 輸出檔名只保留 `A-Z a-z 0-9 . _ -`，其餘字元（含中文）換成底線；碰撞時加 `-2`、`-3`。
- 同樣輸入重跑時，除了 `generated_at` 以外輸出逐位元相同（`--fixed-time` 可讓 `generated_at` 也固定）。

## 行為規則

1. **解析**：只用標準函式庫。工單允許在沒有 `icalendar` 時改寫最小解析；本機沒有該套件，
   因此內建解析處理 line folding、屬性參數、多個 VCALENDAR、多層 BEGIN/END。
2. **分日曆**：依 `X-WR-CALNAME`；沒有就用輸入檔名（不含副檔名）。同名稱的多個來源會合併成一個日曆。
3. **保留原樣**：VTIMEZONE、RRULE、EXDATE、RECURRENCE-ID 與 VEVENT 內所有屬性（含 VALARM）
   都照原始內容與順序輸出，不展開重複事件。
4. **時間窗**：
   - 非重複事件：DTSTART/DTEND 與時間窗有重疊就保留。
   - 重複事件（RRULE）：DTSTART 早於窗結束，且 RRULE 的 UNTIL（若有）晚於窗開始就保留。
5. **重複 UID**：同一個日曆內，同 UID 且無 RECURRENCE-ID 的事件只留 LAST-MODIFIED 較新的一筆，
   並在 stderr 報告。

## 本實作自行決定的部分（工單未明說）

- 時間窗採 `[from, to)`：`from` 當天 00:00:00 UTC 起，`to` 當天 00:00:00 UTC 止（不含 `to` 當天）。
- 非重複事件的「落在窗內」採「與窗有重疊」，不是「完全包含」。
- 沒有 DTEND 的事件以 DTSTART 當作瞬間事件。
- RECURRENCE-ID 例外事件：自身時間落在窗內，或同 UID 的 RRULE 母事件被保留，就一起保留。
- 先去重再過濾時間窗。
- 來源日曆的 VTIMEZONE 全部保留（即使引用它的事件被濾掉），相同 TZID 只留第一個。
- 輸出 .ics 會重新折行（75 octets、CRLF），內容不變但位元組不一定與輸入相同。
- 日曆層的 VERSION / PRODID 固定輸出 `VERSION:2.0` 與本工具的 PRODID；其餘日曆層屬性保留第一個同名者。
- 非 VEVENT / VTIMEZONE 的元件（VTODO、VJOURNAL、VFREEBUSY 等）丟棄並在 stderr 警告。
- 輸出目錄既有的檔案不會清除；manifest 只列本次產出的檔案。

## 未解問題

1. `--to` 是否應包含當天？目前為不含。
2. `--from` / `--to` 只有日期，時區基準為何？目前一律以 UTC 解讀；浮動時間（無 Z、無 TZID）也視為 UTC。
3. 非重複事件「落在窗內」是指重疊還是完全包含？目前為重疊。
4. 沒有 DTEND、只有 DURATION 的事件該怎麼算？目前未實作 DURATION 解析，以 DTSTART 當瞬間事件並警告。
5. RECURRENCE-ID 例外事件的保留規則為何？目前跟著母事件或看自身時間（見上）。
6. 同時有 RRULE 與 RECURRENCE-ID 的事件算母事件還是例外？目前歸為例外。
7. 只有 RDATE 沒有 RRULE 的事件算不算重複事件？工單未提，目前依一般事件處理並警告。
8. 重複 UID 的去重範圍是同一日曆還是跨日曆？目前只在同一日曆內。
9. LAST-MODIFIED 都沒有或相同時留哪一筆？目前留輸入順序的第一筆並警告。
10. 去重與時間窗過濾的先後？目前先去重再過濾。
11. 同名日曆由多個檔案合併時，顏色與日曆層屬性衝突怎麼辦？目前取第一個有值者。
12. 輸出檔名是否允許非 ASCII（例如中文日曆名）？目前不允許，一律轉成底線。
13. 是否要求位元組原樣保留（含原始折行）？目前重新折行，只保證內容相同。
14. manifest 的鍵名、縮排與是否需要格式版本欄位？工單未指定，目前格式見上。
15. 是否要保留來源的 PRODID / VERSION？目前不保留。
16. TZID 無法用 zoneinfo 解析（自訂 VTIMEZONE）時怎麼辦？目前時間窗比對改用 UTC 並警告，
    只影響過濾，不影響輸出內容。是否該改用 VTIMEZONE 內的偏移量？
17. 沒有 UID 的事件怎麼辦？目前全部保留並警告。
18. 是否需要讀取 VTIMEZONE 來驗證輸出？目前只原樣輸出，不驗證。

## 測試

    tests/run.sh

會跑 `python3 -m unittest`，測試資料全部是 `tests/fixtures/*.ics` 內手寫的假資料，
不讀任何真實行事曆或個資。

## 限制遵守

只在 `src/watchos/hostsync/calendar/` 下新增檔案；未修改任何既有檔案、未安裝軟體、未 commit、未 push。
