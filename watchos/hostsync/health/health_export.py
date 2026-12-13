#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""health_export.py — 把 iPhone「健康」App 匯出的 export.zip / export.xml
轉成錶端匯入用的精簡 JSON（工單 WO-M8）。

只做轉換：不推送、不碰裝置、不讀 ~/Library/Health 或任何真實健康資料。
只用 Python 標準函式庫；以 xml.etree.ElementTree.iterparse 串流解析，
每處理完一個頂層元素就 clear()，記憶體不隨檔案大小成長。

用法：
    python3 health_export.py --in export.zip --out DIR \
        --from 2026-11-01 --to 2026-12-13
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import sqlite3
import sys
import tempfile
import zipfile
import xml.etree.ElementTree as ET
from datetime import date, datetime, timedelta, timezone

# 工單指定的 8 個 Record 型別（完整 HKQuantityTypeIdentifier* 名稱）。
WANTED_TYPES = (
    "HKQuantityTypeIdentifierStepCount",
    "HKQuantityTypeIdentifierDistanceWalkingRunning",
    "HKQuantityTypeIdentifierActiveEnergyBurned",
    "HKQuantityTypeIdentifierBasalEnergyBurned",
    "HKQuantityTypeIdentifierHeartRate",
    "HKQuantityTypeIdentifierAppleExerciseTime",
    "HKQuantityTypeIdentifierAppleStandTime",
    "HKQuantityTypeIdentifierFlightsClimbed",
)
HEART_RATE = "HKQuantityTypeIdentifierHeartRate"

# 原檔時間格式：2026-12-01 08:15:00 +0800（第二個格式只是為了不吃掉少數帶毫秒的匯出檔）。
_TS_FORMATS = ("%Y-%m-%d %H:%M:%S %z", "%Y-%m-%d %H:%M:%S.%f %z")
_DATE_FORMAT = "%Y-%m-%d"

# 去重鍵以 128-bit blake2b 摘要保存（碰撞機率可視為 0），存進暫存 SQLite。
_DIGEST_BYTES = 16
_SEEN_BATCH = 50000


# ---------------------------------------------------------------- 工具函式

def parse_ts(text):
    """把 '2026-12-01 08:15:00 +0800' 解析成帶原始時區的 aware datetime。

    先走固定欄位的快速路徑（匯出檔幾乎全是這個形狀），失敗才退回 strptime。
    """
    try:
        if (len(text) == 25 and text[4] == "-" and text[10] == " "
                and text[19] == " " and text[13] == ":" and text[16] == ":"
                and text[20] in ("+", "-")):
            sign = 1 if text[20] == "+" else -1
            tz = timezone(sign * timedelta(
                hours=int(text[21:23]), minutes=int(text[23:25])))
            return datetime(
                int(text[0:4]), int(text[5:7]), int(text[8:10]),
                int(text[11:13]), int(text[14:16]), int(text[17:19]),
                tzinfo=tz,
            )
    except (TypeError, ValueError, IndexError):
        pass
    for fmt in _TS_FORMATS:
        try:
            return datetime.strptime(text, fmt)
        except (ValueError, TypeError):
            continue
    raise ValueError("無法解析時間：%r" % (text,))


def iso_utc(dt):
    """aware datetime -> UTC ISO 8601，尾綴 Z。"""
    return dt.astimezone(timezone.utc).isoformat().replace("+00:00", "Z")


def coerce_value(text):
    """回傳 (值, 是否為數值)。數值以 JSON 浮點數輸出，否則原字串保留。"""
    if text is None:
        return None, False
    try:
        return float(text), True
    except (TypeError, ValueError):
        return text, False


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


class SeenKeys:
    """去重集合：鍵的 128-bit 摘要存進暫存 SQLite 資料庫。

    「同 type/start/end/value/source 只留一筆」必須記住所有相異鍵，記憶體用量
    必然正比於相異樣本數；工單又要求記憶體不隨檔案大小成長，兩者只能靠磁碟
    化解。SQLite 的 page cache 以 PRAGMA cache_size 設上限，所以記憶體固定，
    代價是暫存目錄需要一些磁碟空間（見 README）。
    """

    def __init__(self):
        self._dir = tempfile.mkdtemp(prefix="health_export_seen_")
        self._path = os.path.join(self._dir, "seen.sqlite3")
        self._con = sqlite3.connect(self._path, isolation_level=None)
        self._con.execute("PRAGMA journal_mode=OFF")
        self._con.execute("PRAGMA synchronous=OFF")
        self._con.execute("PRAGMA cache_size=-8000")  # 上限約 8 MB
        self._con.execute("CREATE TABLE seen (k BLOB PRIMARY KEY) WITHOUT ROWID")
        self._con.execute("BEGIN")
        self._pending = 0

    def add(self, digest):
        """回傳 True 表示這是新的鍵，False 表示已經出現過。"""
        before = self._con.total_changes
        self._con.execute("INSERT OR IGNORE INTO seen (k) VALUES (?)", (digest,))
        is_new = self._con.total_changes != before
        self._pending += 1
        if self._pending >= _SEEN_BATCH:
            self._con.execute("COMMIT")
            self._con.execute("BEGIN")
            self._pending = 0
        return is_new

    def has_type(self, type_name):
        return type_name in self._files

    def close(self):
        try:
            self._con.execute("COMMIT")
        except sqlite3.Error:
            pass
        self._con.close()
        shutil.rmtree(self._dir, ignore_errors=True)


def digest_key(parts):
    """把去重鍵（type/start/end/value/source）壓成 128-bit blake2b 摘要。"""
    raw = "\x1f".join(parts).encode("utf-8")
    return hashlib.blake2b(raw, digest_size=_DIGEST_BYTES).digest()


# ---------------------------------------------------------------- 串流解析

def iter_top_level(stream):
    """逐個產出 root 的直接子元素；每產出一個就清掉它與 root 的子節點。

    只在「頂層元素 end 事件」時清 root，那一刻剖析器的堆疊只剩 root，
    不會誤刪還在組裝中的子樹。
    """
    depth = 0
    root = None
    for event, elem in ET.iterparse(stream, events=("start", "end")):
        if event == "start":
            depth += 1
            if depth == 1:
                root = elem
            continue
        if depth == 2:
            yield elem
            elem.clear()
            if root is not None:
                root.clear()
        depth -= 1


def open_input(path):
    """回傳 (可讀的 stream, 關閉函式, 輸入描述 dict)。"""
    if zipfile.is_zipfile(path):
        zf = zipfile.ZipFile(path)
        names = [n for n in zf.namelist() if not n.endswith("/")]
        member = None
        if "apple_health_export/export.xml" in names:
            member = "apple_health_export/export.xml"
        else:
            cands = sorted(n for n in names if os.path.basename(n) == "export.xml")
            if len(cands) == 1:
                member = cands[0]
            elif len(cands) > 1:
                member = cands[0]
                print("警告：zip 內有多個 export.xml，取 %s" % member, file=sys.stderr)
            else:
                xmls = sorted(n for n in names if n.lower().endswith(".xml"))
                if len(xmls) == 1:
                    member = xmls[0]
        if member is None:
            zf.close()
            raise SystemExit("錯誤：%s 內找不到 export.xml，成員：%s" % (path, names))
        return zf.open(member), zf.close, {"path": path, "kind": "zip", "member": member}
    f = open(path, "rb")
    return f, f.close, {"path": path, "kind": "xml", "member": None}


# ---------------------------------------------------------------- 輸出

class SampleWriter:
    """samples/<type>.jsonl 的延遲開檔寫入器。"""

    def __init__(self, out_dir):
        self.dir = os.path.join(out_dir, "samples")
        os.makedirs(self.dir, exist_ok=True)
        self._files = {}
        self._written = set()

    def path_for(self, type_name):
        return os.path.join(self.dir, type_name + ".jsonl")

    def write(self, type_name, obj):
        f = self._files.get(type_name)
        if f is None:
            f = open(self.path_for(type_name), "w", encoding="utf-8")
            self._files[type_name] = f
            self._written.add(type_name)
        f.write(json.dumps(obj, ensure_ascii=False, separators=(",", ":")))
        f.write("\n")

    def has_type(self, type_name):
        return type_name in self._written

    def close(self):
        for f in self._files.values():
            f.close()
        self._files = {}


class DailyCell:
    __slots__ = ("count", "total", "min", "max", "unit")

    def __init__(self, unit):
        self.count = 0
        self.total = 0.0
        self.min = None
        self.max = None
        self.unit = unit

    def add(self, value):
        self.count += 1
        self.total += value
        if self.min is None or value < self.min:
            self.min = value
        if self.max is None or value > self.max:
            self.max = value


class DailyAgg:
    """以「原始時區的當地日期」分日累加。"""

    def __init__(self):
        self._cells = {}

    def add(self, day, type_name, value, unit):
        key = (day, type_name)
        cell = self._cells.get(key)
        if cell is None:
            cell = self._cells[key] = DailyCell(unit)
        cell.add(value)

    def to_json_obj(self):
        out = {}
        for (day, type_name) in sorted(self._cells):
            cell = self._cells[(day, type_name)]
            entry = {"count": cell.count, "unit": cell.unit}
            if type_name == HEART_RATE:
                entry["min"] = round(cell.min, 6)
                entry["avg"] = round(cell.total / cell.count, 6)
                entry["max"] = round(cell.max, 6)
            else:
                entry["sum"] = round(cell.total, 6)
            out.setdefault(day.isoformat(), {})[type_name] = entry
        return out


class TypeStat:
    __slots__ = ("count", "start_min", "end_max")

    def __init__(self):
        self.count = 0
        self.start_min = None
        self.end_max = None

    def add(self, start_dt, end_dt):
        self.count += 1
        if self.start_min is None or start_dt < self.start_min:
            self.start_min = start_dt
        if self.end_max is None or end_dt > self.end_max:
            self.end_max = end_dt

    def to_json_obj(self):
        return {
            "count": self.count,
            "start_min": iso_utc(self.start_min) if self.start_min else None,
            "end_max": iso_utc(self.end_max) if self.end_max else None,
        }


# ---------------------------------------------------------------- 主流程

def convert(in_path, out_dir, date_from=None, date_to=None):
    """轉換入口。回傳寫進 manifest.json 的 dict。"""
    os.makedirs(out_dir, exist_ok=True)
    writer = SampleWriter(out_dir)
    daily = DailyAgg()
    type_stats = {t: TypeStat() for t in WANTED_TYPES}
    skipped_types = {}
    workouts = []
    summaries = []
    counters = {
        "duplicates_removed": 0,
        "out_of_window": 0,
        "bad_time": 0,
        "non_numeric_values": 0,
        "missing_type": 0,
    }
    workout_start_min = None
    workout_end_max = None
    summary_date_min = None
    summary_date_max = None

    stream, closer, input_info = open_input(in_path)
    seen = SeenKeys()  # 暫存 SQLite；即使後面出錯也會在 finally 清掉
    try:
        for elem in iter_top_level(stream):
            tag = elem.tag
            if tag == "Record":
                a = elem.attrib
                t = a.get("type")
                if t is None:
                    counters["missing_type"] += 1
                    continue
                if t not in type_stats:
                    skipped_types[t] = skipped_types.get(t, 0) + 1
                    continue
                try:
                    sdt = parse_ts(a.get("startDate"))
                    edt = parse_ts(a.get("endDate"))
                except ValueError:
                    counters["bad_time"] += 1
                    continue
                local_day = sdt.date()  # 原始時區的當地日期
                if date_from is not None and local_day < date_from:
                    counters["out_of_window"] += 1
                    continue
                if date_to is not None and local_day > date_to:
                    counters["out_of_window"] += 1
                    continue
                value, numeric = coerce_value(a.get("value"))
                source = a.get("sourceName", "")
                start_iso = iso_utc(sdt)
                end_iso = iso_utc(edt)
                key = digest_key((
                    t,
                    start_iso,
                    end_iso,
                    json.dumps(value, ensure_ascii=False),
                    source,
                ))
                if not seen.add(key):
                    counters["duplicates_removed"] += 1
                    continue
                unit = a.get("unit", "")
                writer.write(t, {
                    "start": start_iso,
                    "end": end_iso,
                    "value": value,
                    "unit": unit,
                    "source": source,
                })
                type_stats[t].add(sdt, edt)
                if numeric:
                    daily.add(local_day, t, value, unit)
                else:
                    counters["non_numeric_values"] += 1
            elif tag == "Workout":
                a = elem.attrib
                try:
                    sdt = parse_ts(a.get("startDate"))
                    edt = parse_ts(a.get("endDate"))
                except ValueError:
                    counters["bad_time"] += 1
                    continue
                local_day = sdt.date()
                if date_from is not None and local_day < date_from:
                    counters["out_of_window"] += 1
                    continue
                if date_to is not None and local_day > date_to:
                    counters["out_of_window"] += 1
                    continue
                obj = {"start": iso_utc(sdt), "end": iso_utc(edt)}
                for k, v in a.items():
                    if k in ("startDate", "endDate"):
                        continue
                    obj[k] = coerce_value(v)[0]
                workouts.append(obj)
                if workout_start_min is None or sdt < workout_start_min:
                    workout_start_min = sdt
                if workout_end_max is None or edt > workout_end_max:
                    workout_end_max = edt
            elif tag == "ActivitySummary":
                a = elem.attrib
                try:
                    day = datetime.strptime(a.get("dateComponents", ""), _DATE_FORMAT).date()
                except ValueError:
                    counters["bad_time"] += 1
                    continue
                if date_from is not None and day < date_from:
                    counters["out_of_window"] += 1
                    continue
                if date_to is not None and day > date_to:
                    counters["out_of_window"] += 1
                    continue
                obj = {}
                for k, v in a.items():
                    obj[k] = coerce_value(v)[0]
                summaries.append(obj)
                if summary_date_min is None or day < summary_date_min:
                    summary_date_min = day
                if summary_date_max is None or day > summary_date_max:
                    summary_date_max = day
    finally:
        closer()
        writer.close()
        seen.close()

    # 空的型別也會有一個空檔，讓錶端匯入不必判斷檔案是否存在。
    # 若重跑同一輸出目錄且某型別本次無資料，必須清空舊檔。
    for t in WANTED_TYPES:
        p = writer.path_for(t)
        if not writer.has_type(t):
            open(p, "w", encoding="utf-8").close()

    daily_path = os.path.join(out_dir, "daily.json")
    with open(daily_path, "w", encoding="utf-8") as f:
        json.dump(daily.to_json_obj(), f, ensure_ascii=False, indent=2, sort_keys=True)
        f.write("\n")

    workouts_path = os.path.join(out_dir, "workouts.json")
    with open(workouts_path, "w", encoding="utf-8") as f:
        json.dump(workouts, f, ensure_ascii=False, indent=2)
        f.write("\n")

    summaries_path = os.path.join(out_dir, "activity_summaries.json")
    with open(summaries_path, "w", encoding="utf-8") as f:
        json.dump(summaries, f, ensure_ascii=False, indent=2)
        f.write("\n")

    rel = lambda p: os.path.relpath(p, out_dir).replace(os.sep, "/")
    outputs = {}
    for t in WANTED_TYPES:
        outputs[rel(writer.path_for(t))] = sha256_file(writer.path_for(t))
    for p in (daily_path, workouts_path, summaries_path):
        outputs[rel(p)] = sha256_file(p)

    manifest = {
        "tool": "health_export.py",
        "input": input_info,
        "window": {
            "from": date_from.isoformat() if date_from else None,
            "to": date_to.isoformat() if date_to else None,
        },
        "types": {},
        "workouts": {
            "count": len(workouts),
            "start_min": iso_utc(workout_start_min) if workout_start_min else None,
            "end_max": iso_utc(workout_end_max) if workout_end_max else None,
            "file": rel(workouts_path),
            "sha256": outputs[rel(workouts_path)],
        },
        "activity_summaries": {
            "count": len(summaries),
            "date_min": summary_date_min.isoformat() if summary_date_min else None,
            "date_max": summary_date_max.isoformat() if summary_date_max else None,
            "file": rel(summaries_path),
            "sha256": outputs[rel(summaries_path)],
        },
        "skipped_types": dict(sorted(skipped_types.items())),
        "skipped_total": sum(skipped_types.values()),
        "outputs": dict(sorted(outputs.items())),
    }
    manifest["types"] = {
        t: dict(
            type_stats[t].to_json_obj(),
            file=rel(writer.path_for(t)),
            sha256=outputs[rel(writer.path_for(t))],
        )
        for t in WANTED_TYPES
    }
    manifest.update(counters)

    manifest_path = os.path.join(out_dir, "manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=2, sort_keys=True)
        f.write("\n")
    return manifest


def parse_date_arg(text):
    try:
        return datetime.strptime(text, _DATE_FORMAT).date()
    except ValueError:
        raise argparse.ArgumentTypeError("日期格式應為 YYYY-MM-DD：%r" % (text,))


def build_parser():
    p = argparse.ArgumentParser(
        prog="health_export.py",
        description="把 Apple 健康匯出檔（export.zip 或 export.xml）轉成錶端匯入用的精簡 JSON。",
    )
    p.add_argument("--in", dest="in_path", required=True, help="export.zip 或 export.xml")
    p.add_argument("--out", dest="out_dir", required=True, help="輸出目錄")
    p.add_argument("--from", dest="date_from", type=parse_date_arg, default=None,
                   help="起始日期（含），YYYY-MM-DD")
    p.add_argument("--to", dest="date_to", type=parse_date_arg, default=None,
                   help="結束日期（含），YYYY-MM-DD")
    return p


def main(argv=None):
    args = build_parser().parse_args(argv)
    if args.date_from and args.date_to and args.date_from > args.date_to:
        print("錯誤：--from 晚於 --to", file=sys.stderr)
        return 2
    try:
        manifest = convert(args.in_path, args.out_dir, args.date_from, args.date_to)
    except ET.ParseError as e:
        print("錯誤：XML 解析失敗：%s" % e, file=sys.stderr)
        return 1
    except OSError as e:
        print("錯誤：%s" % e, file=sys.stderr)
        return 1

    total = sum(v["count"] for v in manifest["types"].values())
    print("輸入      : %s (%s)" % (manifest["input"]["path"], manifest["input"]["kind"]))
    print("輸出      : %s" % args.out_dir)
    print("樣本      : %d 筆（去重移除 %d）" % (total, manifest["duplicates_removed"]))
    for t in WANTED_TYPES:
        print("  %-46s %8d" % (t, manifest["types"][t]["count"]))
    print("訓練      : %d" % manifest["workouts"]["count"])
    print("活動摘要  : %d" % manifest["activity_summaries"]["count"])
    print("略過型別  : %d 種 / %d 筆" % (len(manifest["skipped_types"]), manifest["skipped_total"]))
    print("窗外      : %d，時間無法解析：%d，非數值 value：%d" % (
        manifest["out_of_window"], manifest["bad_time"], manifest["non_numeric_values"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
