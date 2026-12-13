# health_export — Apple 健康匯出檔轉換工具（工單 WO-M8）

把 iPhone「健康」App「輸出所有健康資料」產生的 `export.zip`（內含
`apple_health_export/export.xml`）轉成錶端匯入用的精簡 JSON。

只做轉換：**不推送、不碰裝置**。只用 Python 標準函式庫，不安裝任何東西。

## 用法

```bash
python3 health_export.py --in export.zip --out DIR \
    --from 2026-11-01 --to 2026-12-13
```

| 參數 | 必填 | 說明 |
| --- | --- | --- |
| `--in` | 是 | `export.zip` 或 `export.xml`。用 `zipfile.is_zipfile` 判斷，不看副檔名。 |
| `--out` | 是 | 輸出目錄，不存在會建立。 |
| `--from` | 否 | 起始日期（含），`YYYY-MM-DD`。不給就不過濾。 |
| `--to` | 否 | 結束日期（含），`YYYY-MM-DD`。不給就不過濾。 |

`--from` 晚於 `--to` 會以 exit code 2 結束。

## 輸入

zip 會直接以串流方式讀取成員，不解壓到磁碟。成員挑選順序：

1. `apple_health_export/export.xml`
2. 剛好一個檔名為 `export.xml` 的成員
3. 多個 `export.xml`：取排序後第一個，並在 stderr 警告
4. 剛好一個 `.xml` 成員
5. 都沒有：列出成員後以錯誤結束

解析用 `xml.etree.ElementTree.iterparse`，只處理 root 的直接子元素；
每處理完一個就 `elem.clear()` 並清掉 root 的子節點，所以記憶體不隨檔案大小成長。

只取這 8 個 `Record` 型別：

`HKQuantityTypeIdentifierStepCount`、`DistanceWalkingRunning`、`ActiveEnergyBurned`、
`BasalEnergyBurned`、`HeartRate`、`AppleExerciseTime`、`AppleStandTime`、`FlightsClimbed`

再加上 `Workout` 元素與 `ActivitySummary` 元素。其他 `Record` 型別略過並逐型別計數。

## 輸出

### `samples/<type>.jsonl`

檔名是完整型別名稱，例如 `samples/HKQuantityTypeIdentifierStepCount.jsonl`。
每行一個 JSON 物件，鍵順序固定：

```json
{"start":"2026-12-01T00:15:00Z","end":"2026-12-01T00:20:00Z","value":500.0,"unit":"count","source":"iPhone"}
```

- `start` / `end`：原檔格式 `2026-12-01 08:15:00 +0800` 轉成 **UTC ISO 8601**，尾綴 `Z`。
- `value`：JSON 浮點數。**原單位保留，不做任何換算**。
- `unit`：原檔的 `unit` 字串。
- `source`：原檔的 `sourceName`。
- 行序就是原檔順序，沒有排序。
- 沒有資料的型別也會產生一個空檔，讓錶端不必判斷檔案存不存在。

### `daily.json`

每日每型別的彙總，鍵是日期：

```json
{
  "2026-12-01": {
    "HKQuantityTypeIdentifierHeartRate": {"count": 3, "unit": "count/min", "min": 60.0, "avg": 80.0, "max": 100.0},
    "HKQuantityTypeIdentifierStepCount": {"count": 2, "unit": "count", "sum": 800.0}
  }
}
```

心率是 `min` / `avg` / `max`，其餘型別是 `sum`。`sum` 與 `avg` 四捨五入到小數第 6 位。

**分日理由**：分日用**原始時區的當地日期**（`startDate` 自己的時區偏移），不是 UTC 日期。
使用者在「健康」App 看到的每日數字就是照當地日期累積的；改用 UTC 分日會把跨時區旅行的
同一天切成兩天，也會和 `ActivitySummary` 的 `dateComponents`（同樣是當地日期）對不上。

### `workouts.json`

陣列。`start` / `end` 轉成 UTC ISO 8601；其餘屬性原樣保留（看起來像數值的轉成數字）。

```json
[{"start":"2026-11-30T23:00:00Z","end":"2026-11-30T23:30:30Z",
  "workoutActivityType":"HKWorkoutActivityTypeRunning","duration":30.5,"durationUnit":"min",
  "totalEnergyBurned":250.5,"totalEnergyBurnedUnit":"kcal","sourceName":"Apple Watch","sourceVersion":"11.1"}]
```

### `activity_summaries.json`

陣列，屬性原樣保留（`dateComponents` 是當地日期字串）。

### `manifest.json`

- `input`：輸入路徑、種類（`zip` / `xml`）、zip 成員名。
- `window`：`--from` / `--to`。
- `types`：每個型別的 `count`、`start_min`、`end_max`、`file`、`sha256`。
- `workouts` / `activity_summaries`：筆數、時間範圍、檔案、sha256。
- `skipped_types` / `skipped_total`：略過的型別與筆數。
- `outputs`：每個輸出檔（相對路徑）的 sha256。`manifest.json` 自己不在裡面。
- 計數：`duplicates_removed`、`out_of_window`、`bad_time`、`non_numeric_values`、`missing_type`。

## 去重

重複樣本（**同 type、start、end、value、source**）只留一筆，之後出現的那筆丟掉。
去重鍵用的是輸出欄位，所以同一個 UTC 瞬間、但原始時區偏移不同的兩筆算重複。

**多來源重疊（iPhone 與手錶）不去重、也不挑來源**，全部原樣保留。
這是已知限制：每日總和會把重疊的來源重複計算，錶端要自己決定怎麼處理。

## 記憶體

去重必須記住所有相異鍵，記憶體用量本來就會正比於相異樣本數；工單又要求記憶體不隨檔案
大小成長。兩者靠磁碟化解：去重鍵的 128-bit blake2b 摘要寫進**暫存 SQLite 資料庫**
（`tempfile.mkdtemp`，跑完即刪），page cache 以 `PRAGMA cache_size=-8000` 壓在約 8 MB。

實測（合成檔，全部樣本時間都不重複）：

| 檔案大小 | Record 筆數 | 子行程 RSS 峰值 |
| --- | --- | --- |
| 100 MB | 約 28.9 萬 | 35.6 MB |
| 200 MB | 約 57.8 萬 | 41.0 MB |
| 400 MB | 約 115.6 萬 | 41.3 MB |

代價是暫存磁碟：每百萬筆相異樣本約幾十 MB。

## 測試

```bash
./tests/run.sh
```

跑 `python3 -m unittest -v`，涵蓋：手寫 `tests/data/handwritten.xml` 的基本解析、跨時區、
跨午夜分日、原單位保留、重複樣本、多來源不去重、時間窗過濾、zip 與 xml 兩種輸入、
manifest sha256、CLI，以及一個 200 MB 合成檔的記憶體峰值（`resource.getrusage`，上限 100 MB）。

測試資料全部是手寫或 `tests/fixtures.py` 產生的合成檔，**不讀 `~/Library/Health` 或任何真實健康資料**。

## 未解問題

工單沒有寫、我做了選擇的地方（要改的話請回報）：

1. `daily.json`、`workouts.json`、`activity_summaries.json` 的確切 schema 工單沒指定，以上是我採用的結構。
2. **跨午夜樣本**：整筆歸 `start` 的當地日期，不按時間比例拆分到兩天。
3. **時間窗基準**：`--from` / `--to` 與樣本 `start` 的原始時區當地日期比較，兩端都含。
4. UTC ISO 8601 用 `Z` 尾綴，不是 `+00:00`。
5. `source` 取 `sourceName`；沒有用 `device` 或 `sourceVersion`。
6. `value` 一律輸出 JSON 浮點數；解析不出數值的原字串保留、計入 `non_numeric_values`，而且不進 `daily.json`。
7. 去重鍵用輸出欄位（UTC 時間）而不是原檔字串，見上方「去重」。
8. 去重集合放暫存 SQLite（記憶體固定、吃暫存磁碟）。如果不能接受暫存磁碟，改回記憶體集合就會讓記憶體隨相異樣本數成長。
9. 去重用 128-bit 摘要，碰撞機率視為 0，但不是嚴格保證。
10. `Workout` 內嵌的 `WorkoutStatistics` / `MetadataEntry` 沒有匯出，只保留 `Workout` 自己的屬性。
11. 心率 `avg` 是算術平均，沒有做時間加權。
12. 略過計數只涵蓋 `Record` 的 `type`；`Me`、`ExportDate` 等其他頂層元素不處理也不計數。
13. 沒有資料的型別仍產生空檔。
14. 原檔時間格式若帶毫秒也能解析（第二個 strptime 格式），但這是為了不吃掉少數匯出檔，不是工單要求。
