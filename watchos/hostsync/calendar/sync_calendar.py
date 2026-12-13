#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""sync_calendar.py — Mac 端行事曆匯出工具（工單 WO-M3）。

把一或多個 .ics 檔整理成「每個日曆一個標準 .ics + manifest.json」的交換格式。
只做 Mac 端轉換：不推送、不碰裝置、不展開重複事件。

只用標準函式庫。本機沒有 icalendar 套件時（工單允許），以內建的最小
RFC 5545 行解析取代：處理 line folding、屬性參數、多個 VCALENDAR。

用法：
    sync_calendar.py --in a.ics b.ics --out DIR \
        --from 2026-11-13 --to 2027-12-13 [--fixed-time 2026-01-01T00:00:00Z]
"""

import argparse
import hashlib
import json
import os
import re
import sys
from datetime import datetime, timezone

try:
    from zoneinfo import ZoneInfo, ZoneInfoNotFoundError
except ImportError:  # pragma: no cover - 舊版 Python 沒有 zoneinfo
    ZoneInfo = None

    class ZoneInfoNotFoundError(Exception):
        pass


PRODID = "-//watchOS-but-on-iPod-nano//sync_calendar.py//EN"
FOLD_LIMIT = 75  # RFC 5545：每行（含折行後的續行）最多 75 octets
CRLF = "\r\n"

_TZ_CACHE = {}


def warn(message):
    """把警告寫到 stderr（工單要求重複 UID 等情況要在 stderr 報告）。"""
    sys.stderr.write("warning: %s\n" % message)


class IcsError(Exception):
    """輸入 .ics 不符合預期格式時拋出。"""


class Component(object):
    """一個 BEGIN/END 區塊。

    items 保留原始順序，內容是 ("prop", 屬性行) 或 ("comp", 子 Component)，
    這樣輸出時可以原樣重現元件內部的排列。
    """

    def __init__(self, name):
        self.name = name
        self.items = []

    @property
    def props(self):
        return [value for kind, value in self.items if kind == "prop"]

    @property
    def children(self):
        return [value for kind, value in self.items if kind == "comp"]

    def first(self, prop_name):
        wanted = prop_name.upper()
        for kind, value in self.items:
            if kind == "prop" and split_property(value)[0] == wanted:
                return value
        return None

    def value(self, prop_name):
        line = self.first(prop_name)
        if line is None:
            return None
        return split_property(line)[2].strip()


def split_property(line):
    """把一行屬性拆成 (NAME, [參數...], VALUE)。

    參數值若用雙引號包起來，裡面的冒號不算屬性值的分隔符。
    """
    in_quote = False
    for index, char in enumerate(line):
        if char == '"':
            in_quote = not in_quote
        elif char == ":" and not in_quote:
            head = line[:index]
            value = line[index + 1:]
            parts = head.split(";")
            name = parts[0].strip().upper()
            if not name:
                raise IcsError("屬性行缺少名稱：%r" % line)
            return name, parts[1:], value
    raise IcsError("屬性行沒有冒號：%r" % line)


def param_map(params):
    """把參數列表轉成 {KEY: VALUE}，去掉參數值的雙引號。"""
    result = {}
    for param in params:
        if "=" not in param:
            continue
        key, value = param.split("=", 1)
        result[key.strip().upper()] = value.strip().strip('"')
    return result


def unfold_lines(text):
    """把 .ics 文字展開成屬性行：處理 CRLF 與 line folding。"""
    if text.startswith("\ufeff"):
        text = text[1:]
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    lines = []
    for line in text.split("\n"):
        if line[:1] in (" ", "\t") and lines:
            lines[-1] += line[1:]
        else:
            lines.append(line)
    return [line for line in lines if line.strip()]


def parse_components(lines):
    """把展開後的屬性行組成元件樹；頂層回傳多個 VCALENDAR。"""
    roots = []
    stack = []
    for line in lines:
        name, _params, value = split_property(line)
        if name == "BEGIN":
            component = Component(value.strip().upper())
            if stack:
                stack[-1].items.append(("comp", component))
            else:
                roots.append(component)
            stack.append(component)
        elif name == "END":
            if not stack:
                raise IcsError("END 出現在對應的 BEGIN 之前：%r" % line)
            closing = value.strip().upper()
            if stack[-1].name != closing:
                raise IcsError("BEGIN/END 不成對：%s 對上 %s" % (stack[-1].name, closing))
            stack.pop()
        else:
            if not stack:
                raise IcsError("屬性出現在任何 BEGIN 之外：%r" % line)
            stack[-1].items.append(("prop", line))
    if stack:
        raise IcsError("有 BEGIN 沒有對應的 END：%s" % stack[-1].name)
    return roots


def serialize(component):
    """把元件轉回屬性行（未折行），內容與順序原樣保留。"""
    out = ["BEGIN:%s" % component.name]
    for kind, value in component.items:
        if kind == "prop":
            out.append(value)
        else:
            out.extend(serialize(value))
    out.append("END:%s" % component.name)
    return out


def fold_line(line):
    """依 RFC 5545 折行：每行最多 75 octets，續行以一個空白開頭。

    不會把多位元組字元切斷。
    """
    raw = line.encode("utf-8")
    if len(raw) <= FOLD_LIMIT:
        return [line]
    out = []
    pos = 0
    limit = FOLD_LIMIT
    while pos < len(raw):
        chunk = raw[pos:pos + limit]
        while chunk:
            try:
                text = chunk.decode("utf-8")
                break
            except UnicodeDecodeError:
                chunk = chunk[:-1]
        else:
            text = ""
        out.append(text if not out else " " + text)
        pos += len(chunk)
        limit = FOLD_LIMIT - 1
    return out


def escape_text(value):
    """RFC 5545 TEXT 轉義（只用在工具自己產生的屬性值上）。"""
    return (
        value.replace("\\", "\\\\")
        .replace(";", "\\;")
        .replace(",", "\\,")
        .replace("\n", "\\n")
    )


def unescape_text(value):
    """RFC 5545 TEXT 反轉義（用在日曆名稱這類要放進 manifest 的值）。"""
    out = []
    index = 0
    while index < len(value):
        char = value[index]
        if char == "\\" and index + 1 < len(value):
            nxt = value[index + 1]
            if nxt in ("n", "N"):
                out.append("\n")
            else:
                out.append(nxt)
            index += 2
            continue
        out.append(char)
        index += 1
    return "".join(out)


_DT_RE = re.compile(r"^(\d{4})(\d{2})(\d{2})(?:T(\d{2})(\d{2})(\d{2})(Z)?)?$")


def resolve_tzid(tzid, context=""):
    """用 zoneinfo 解析 TZID；解析不到回 None 並警告一次。"""
    if tzid in _TZ_CACHE:
        return _TZ_CACHE[tzid]
    tz = None
    if ZoneInfo is not None:
        for candidate in (tzid, tzid.lstrip("/")):
            try:
                tz = ZoneInfo(candidate)
                break
            except (ZoneInfoNotFoundError, KeyError, ValueError, OSError):
                continue
    if tz is None:
        warn("無法解析 TZID %r%s，時間窗比對改用 UTC" % (
            tzid, ("（%s）" % context) if context else ""))
    _TZ_CACHE[tzid] = tz
    return tz


def parse_datetime(line, context=""):
    """把 DATE / DATE-TIME 屬性行轉成 UTC aware datetime。

    - 帶 Z：UTC。
    - 帶 TZID：能解析就換算成 UTC，否則視為 UTC（並警告）。
    - 沒有時間（VALUE=DATE 或只有 8 位數字）：當天 00:00 UTC。
    - 浮動時間（沒 Z 也沒 TZID）：視為 UTC。
    """
    _name, params, value = split_property(line)
    match = _DT_RE.match(value.strip())
    if not match:
        raise IcsError("日期時間格式無法解析：%r" % line)
    year, month, day, hour, minute, second, zulu = match.groups()
    try:
        if hour is None:
            moment = datetime(int(year), int(month), int(day))
        else:
            moment = datetime(
                int(year), int(month), int(day),
                int(hour), int(minute), int(second),
            )
    except ValueError as exc:
        raise IcsError("日期時間不合法（%s）：%r" % (exc, line))
    if zulu:
        return moment.replace(tzinfo=timezone.utc)
    tzid = param_map(params).get("TZID")
    if tzid:
        tz = resolve_tzid(tzid, context)
        if tz is not None:
            return moment.replace(tzinfo=tz).astimezone(timezone.utc)
    return moment.replace(tzinfo=timezone.utc)


def parse_window_date(text, label):
    match = re.fullmatch(r"(\d{4})-(\d{2})-(\d{2})", text.strip())
    if not match:
        raise IcsError("%s 必須是 YYYY-MM-DD：%s" % (label, text))
    year, month, day = match.groups()
    try:
        return datetime(int(year), int(month), int(day), tzinfo=timezone.utc)
    except ValueError as exc:
        raise IcsError("%s 不是合法日期（%s）：%s" % (label, exc, text))


def parse_fixed_time(text):
    raw = text.strip()
    candidate = raw[:-1] + "+00:00" if raw.endswith("Z") else raw
    try:
        moment = datetime.fromisoformat(candidate)
    except ValueError:
        raise IcsError("--fixed-time 必須是 ISO 8601 時間：%s" % text)
    if moment.tzinfo is None:
        moment = moment.replace(tzinfo=timezone.utc)
    return moment.astimezone(timezone.utc)


def format_utc(moment):
    return moment.astimezone(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def safe_filename(name):
    """把日曆名稱換成安全檔名（不含副檔名）。"""
    cleaned = re.sub(r"[^A-Za-z0-9._-]+", "_", name.strip())
    cleaned = cleaned.lstrip("._-").rstrip(".")
    if not cleaned:
        cleaned = "calendar"
    return cleaned[:80]


def unique_filename(base, used):
    candidate = base
    counter = 2
    while candidate.lower() in used:
        candidate = "%s-%d" % (base, counter)
        counter += 1
    used.add(candidate.lower())
    return candidate


def collect(inputs):
    """讀所有輸入檔，回傳 [(日曆名稱, 名稱屬性行, VCALENDAR 元件)]，依輸入順序。"""
    calendars = []
    for path in inputs:
        try:
            with open(path, "rb") as handle:
                raw = handle.read()
        except OSError as exc:
            raise IcsError("無法讀取 %s：%s" % (path, exc))
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError:
            warn("%s 不是 UTF-8，改用 replacement 字元解碼" % path)
            text = raw.decode("utf-8", errors="replace")
        found = 0
        for root in parse_components(unfold_lines(text)):
            if root.name != "VCALENDAR":
                warn("%s：忽略頂層元件 %s" % (path, root.name))
                continue
            found += 1
            raw_name = root.value("X-WR-CALNAME")
            if raw_name:
                name = unescape_text(raw_name)
                name_line = root.first("X-WR-CALNAME")
            else:
                name = os.path.splitext(os.path.basename(path))[0]
                name_line = "X-WR-CALNAME:%s" % escape_text(name)
            calendars.append((name, name_line, root))
        if found == 0:
            warn("%s：沒有任何 VCALENDAR" % path)
    return calendars


def group_calendars(calendars):
    """依日曆名稱分組，合併同名稱的來源。"""
    groups = {}
    for name, name_line, root in calendars:
        group = groups.get(name)
        if group is None:
            group = {
                "name": name,
                "name_line": name_line,
                "color": None,
                "cal_props": [],
                "seen_props": set(),
                "vtimezones": [],
                "tz_keys": set(),
                "events": [],
            }
            groups[name] = group
        color = root.value("X-APPLE-CALENDAR-COLOR")
        if color and group["color"] is None:
            group["color"] = color
        for line in root.props:
            prop_name = split_property(line)[0]
            if prop_name in ("VERSION", "PRODID", "X-WR-CALNAME",
                             "X-APPLE-CALENDAR-COLOR"):
                continue
            if prop_name in group["seen_props"]:
                continue
            group["seen_props"].add(prop_name)
            group["cal_props"].append(line)
        for child in root.children:
            if child.name == "VEVENT":
                group["events"].append(child)
            elif child.name == "VTIMEZONE":
                tzid = child.value("TZID") or ""
                key = tzid if tzid else "\n".join(serialize(child))
                if key in group["tz_keys"]:
                    continue
                group["tz_keys"].add(key)
                group["vtimezones"].append(child)
            else:
                warn("日曆 %r：忽略元件 %s" % (name, child.name))
    return groups


def last_modified(event, calendar_name, uid):
    line = event.first("LAST-MODIFIED")
    if line is None:
        return None
    try:
        return parse_datetime(line)
    except IcsError as exc:
        warn("日曆 %r：UID %s 的 LAST-MODIFIED 無法解析（%s）" % (calendar_name, uid, exc))
        return None


def dedup_events(events, calendar_name):
    """同 UID 且無 RECURRENCE-ID 的事件只留 LAST-MODIFIED 較新的一筆。"""
    by_uid = {}
    order = []
    for event in events:
        if event.first("RECURRENCE-ID") is not None:
            continue
        uid = event.value("UID")
        if not uid:
            warn("日曆 %r：有事件沒有 UID，無法去重，全部保留" % calendar_name)
            continue
        if uid not in by_uid:
            by_uid[uid] = []
            order.append(uid)
        by_uid[uid].append(event)

    dropped = set()
    for uid in order:
        group = by_uid[uid]
        if len(group) < 2:
            continue
        stamps = [last_modified(event, calendar_name, uid) for event in group]
        known = [stamp for stamp in stamps if stamp is not None]
        newest = max(known) if known else None
        keep_index = 0
        for index, stamp in enumerate(stamps):
            if stamp == newest:
                keep_index = index
                break
        kept = group[keep_index]
        for index, event in enumerate(group):
            if index != keep_index:
                dropped.add(id(event))
        warn("日曆 %r：UID %s 重複 %d 筆，保留 LAST-MODIFIED=%s 的那一筆，捨棄 %d 筆" % (
            calendar_name, uid, len(group),
            kept.value("LAST-MODIFIED") or "(無)", len(group) - 1))
    return [event for event in events if id(event) not in dropped]


def event_span(event, context):
    """回傳 (start, end) 的 UTC datetime；無法判定時回 (None, None)。"""
    start_line = event.first("DTSTART")
    if start_line is None:
        warn("%s：沒有 DTSTART，事件被略過" % context)
        return None, None
    try:
        start = parse_datetime(start_line, context)
    except IcsError as exc:
        warn("%s：DTSTART 無法解析（%s），事件被略過" % (context, exc))
        return None, None
    end_line = event.first("DTEND")
    if end_line is not None:
        try:
            return start, parse_datetime(end_line, context)
        except IcsError as exc:
            warn("%s：DTEND 無法解析（%s），以 DTSTART 當作瞬間事件" % (context, exc))
            return start, start
    if event.first("DURATION") is not None:
        warn("%s：只有 DURATION 沒有 DTEND，未實作 DURATION 解析，以 DTSTART 當作瞬間事件" % context)
    return start, start


def rrule_until(event, context):
    line = event.first("RRULE")
    if line is None:
        return None
    _name, _params, value = split_property(line)
    for part in value.split(";"):
        key, sep, raw = part.partition("=")
        if not sep or key.strip().upper() != "UNTIL":
            continue
        try:
            return parse_datetime("UNTIL:" + raw.strip(), context)
        except IcsError as exc:
            warn("%s：RRULE 的 UNTIL 無法解析（%s），視為沒有 UNTIL" % (context, exc))
            return None
    return None


def in_window(start, end, window_start, window_end):
    if end < start:
        end = start
    if end == start:
        return window_start <= start < window_end
    return start < window_end and end > window_start


def filter_events(events, window_start, window_end, calendar_name):
    """依工單的時間窗規則過濾，不展開重複事件。"""
    decisions = {}
    kept_masters = set()

    for event in events:
        uid = event.value("UID") or ""
        context = "日曆 %r UID %s" % (calendar_name, uid or "(無 UID)")
        has_rrule = event.first("RRULE") is not None
        has_rid = event.first("RECURRENCE-ID") is not None
        if has_rrule and not has_rid:
            start, _end = event_span(event, context)
            if start is None:
                decisions[id(event)] = False
                continue
            until = rrule_until(event, context)
            keep = start < window_end and (until is None or until > window_start)
            decisions[id(event)] = keep
            if keep and uid:
                kept_masters.add(uid)
        elif has_rid:
            decisions[id(event)] = None  # 第二輪再決定
        else:
            if event.first("RDATE") is not None:
                warn("%s：只有 RDATE 沒有 RRULE，工單未定義，依一般事件規則處理" % context)
            start, end = event_span(event, context)
            decisions[id(event)] = (
                start is not None and in_window(start, end, window_start, window_end)
            )

    for event in events:
        if decisions.get(id(event)) is not None:
            continue
        uid = event.value("UID") or ""
        context = "日曆 %r UID %s" % (calendar_name, uid or "(無 UID)")
        start, end = event_span(event, context)
        own = start is not None and in_window(start, end, window_start, window_end)
        decisions[id(event)] = bool(own or (uid and uid in kept_masters))

    return [event for event in events if decisions.get(id(event))]


def build_ics(group, events):
    lines = [
        "BEGIN:VCALENDAR",
        "VERSION:2.0",
        "PRODID:%s" % PRODID,
        group["name_line"],
    ]
    if group["color"]:
        lines.append("X-APPLE-CALENDAR-COLOR:%s" % group["color"])
    lines.extend(group["cal_props"])
    for timezone_component in group["vtimezones"]:
        lines.extend(serialize(timezone_component))
    for event in events:
        lines.extend(serialize(event))
    lines.append("END:VCALENDAR")
    return lines


def write_ics(path, lines):
    folded = []
    for line in lines:
        folded.extend(fold_line(line))
    data = (CRLF.join(folded) + CRLF).encode("utf-8")
    with open(path, "wb") as handle:
        handle.write(data)
    return hashlib.sha256(data).hexdigest()


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="把 .ics 檔整理成每個日曆一個 .ics 加 manifest.json（Mac 端轉換）。")
    parser.add_argument("--in", dest="inputs", nargs="+", required=True,
                        help="輸入的 .ics 檔（一或多個）")
    parser.add_argument("--out", dest="out", required=True, help="輸出目錄")
    parser.add_argument("--from", dest="date_from", required=True,
                        help="時間窗起點 YYYY-MM-DD（含）")
    parser.add_argument("--to", dest="date_to", required=True,
                        help="時間窗終點 YYYY-MM-DD（不含）")
    parser.add_argument("--fixed-time", dest="fixed_time", default=None,
                        help="固定 manifest 的產生時間（ISO 8601 UTC），供測試重現")
    args = parser.parse_args(argv)

    _TZ_CACHE.clear()
    try:
        window_start = parse_window_date(args.date_from, "--from")
        window_end = parse_window_date(args.date_to, "--to")
        if window_end <= window_start:
            raise IcsError("--to 必須晚於 --from")
        if args.fixed_time:
            generated = parse_fixed_time(args.fixed_time)
        else:
            generated = datetime.now(timezone.utc)

        calendars = collect(args.inputs)
        groups = group_calendars(calendars)

        os.makedirs(args.out, exist_ok=True)
        used_names = set()
        entries = []
        total_events = 0
        for name in sorted(groups):
            group = groups[name]
            events = dedup_events(group["events"], name)
            events = filter_events(events, window_start, window_end, name)
            filename = unique_filename(safe_filename(name), used_names) + ".ics"
            digest = write_ics(os.path.join(args.out, filename), build_ics(group, events))
            entries.append({
                "name": name,
                "color": group["color"],
                "event_count": len(events),
                "file": filename,
                "sha256": digest,
            })
            total_events += len(events)

        manifest = {
            "generated_at": format_utc(generated),
            "window": {"from": args.date_from, "to": args.date_to},
            "calendars": entries,
        }
        manifest_data = (json.dumps(manifest, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
        with open(os.path.join(args.out, "manifest.json"), "wb") as handle:
            handle.write(manifest_data)
    except IcsError as exc:
        sys.stderr.write("error: %s\n" % exc)
        return 2

    print("wrote %d calendar(s), %d event(s) to %s" % (len(entries), total_events, args.out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
