#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""tests/fixtures.py — 產生測試用的合成匯出檔（工單 WO-M8）。

全部資料都是這裡捏造的，不會讀 ~/Library/Health 或任何真實健康資料。
"""

from __future__ import annotations

import os
import zipfile
from datetime import datetime, timedelta

HEADER = '<?xml version="1.0" encoding="UTF-8"?>\n<HealthData locale="zh_TW">\n'
FOOTER = "</HealthData>\n"

WANTED = (
    "HKQuantityTypeIdentifierStepCount",
    "HKQuantityTypeIdentifierDistanceWalkingRunning",
    "HKQuantityTypeIdentifierActiveEnergyBurned",
    "HKQuantityTypeIdentifierBasalEnergyBurned",
    "HKQuantityTypeIdentifierHeartRate",
    "HKQuantityTypeIdentifierAppleExerciseTime",
    "HKQuantityTypeIdentifierAppleStandTime",
    "HKQuantityTypeIdentifierFlightsClimbed",
)
SKIPPED = (
    "HKQuantityTypeIdentifierBodyMass",
    "HKCategoryTypeIdentifierSleepAnalysis",
)


def record(type_name, start, end, value, unit="count", source="iPhone"):
    return ('<Record type="%s" sourceName="%s" sourceVersion="18.1" unit="%s" '
            'creationDate="%s" startDate="%s" endDate="%s" value="%s"/>'
            % (type_name, source, unit, start, start, end, value))


def workout(start, end, activity="HKWorkoutActivityTypeRunning", duration="30.5",
            duration_unit="min", energy="250.5", energy_unit="kcal", source="Apple Watch"):
    return ('<Workout workoutActivityType="%s" duration="%s" durationUnit="%s" '
            'totalEnergyBurned="%s" totalEnergyBurnedUnit="%s" sourceName="%s" '
            'sourceVersion="11.1" startDate="%s" endDate="%s"/>'
            % (activity, duration, duration_unit, energy, energy_unit, source, start, end))


def summary(date_components, energy="450.5", energy_unit="kcal", energy_goal="500",
            exercise="30", stand="12"):
    return ('<ActivitySummary dateComponents="%s" activeEnergyBurned="%s" '
            'activeEnergyBurnedUnit="%s" activeEnergyBurnedGoal="%s" '
            'appleExerciseTime="%s" appleStandHours="%s"/>'
            % (date_components, energy, energy_unit, energy_goal, exercise, stand))


def write_xml(path, body_lines):
    """把手寫的元素串成一份完整的 export.xml。"""
    with open(path, "w", encoding="utf-8") as f:
        f.write(HEADER)
        f.write(' <ExportDate value="2026-12-13 03:00:00 +0800"/>\n')
        f.write(' <Me HKCharacteristicTypeIdentifierBiologicalSex="HKBiologicalSexNotSet"/>\n')
        for line in body_lines:
            f.write(" " + line + "\n")
        f.write(FOOTER)
    return path


def make_zip(xml_path, zip_path, member="apple_health_export/export.xml"):
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as zf:
        zf.write(xml_path, member)
    return zip_path


def write_big_xml(path, target_bytes):
    """串流寫出一個約 target_bytes 的合成匯出檔。

    回傳 (總筆數,  whitelist 內筆數, 被略過筆數)。全部樣本時間都不重複，
    所以去重集合會被逼到最滿的情況。
    """
    types = WANTED + SKIPPED
    base = datetime(2026, 1, 1, 0, 0, 0)
    total = 0
    wanted = 0
    skipped = 0
    written = 0
    with open(path, "w", encoding="utf-8") as f:
        f.write(HEADER)
        written += len(HEADER)
        while written < target_bytes:
            buf = []
            for _ in range(2000):
                t = types[total % len(types)]
                if t in WANTED:
                    wanted += 1
                else:
                    skipped += 1
                start = base + timedelta(minutes=total)
                end = start + timedelta(minutes=1)
                s = start.strftime("%Y-%m-%d %H:%M:%S") + " +0800"
                e = end.strftime("%Y-%m-%d %H:%M:%S") + " +0800"
                buf.append(
                    '<Record type="%s" sourceName="iPhone" sourceVersion="18.1" '
                    'device="&lt;&lt;HKDevice: 0x1&gt;, name:iPhone, manufacturer:Apple Inc., '
                    'model:iPhone, hardware:iPhone16,2, software:18.1&gt;" unit="count" '
                    'creationDate="%s" startDate="%s" endDate="%s" value="%d"/>\n'
                    % (t, s, s, e, total % 1000))
                total += 1
            chunk = "".join(buf)
            f.write(chunk)
            written += len(chunk)
        f.write(FOOTER)
    return total, wanted, skipped
