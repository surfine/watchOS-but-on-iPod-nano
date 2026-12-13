#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""tests/test_health_export.py — health_export.py 的單元測試（工單 WO-M8）。

測試資料全部是 tests/data/handwritten.xml 或 fixtures.py 產生的合成檔，
不會讀使用者的健康資料。
"""

from __future__ import annotations

import json
import os
import resource
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
TOOL = os.path.join(ROOT, "health_export.py")
sys.path.insert(0, ROOT)
sys.path.insert(0, HERE)

import fixtures  # noqa: E402
import health_export  # noqa: E402

STEPS = "HKQuantityTypeIdentifierStepCount"
HEART = "HKQuantityTypeIdentifierHeartRate"
DIST = "HKQuantityTypeIdentifierDistanceWalkingRunning"
ENERGY = "HKQuantityTypeIdentifierActiveEnergyBurned"
BASAL = "HKQuantityTypeIdentifierBasalEnergyBurned"
EXERCISE = "HKQuantityTypeIdentifierAppleExerciseTime"
STAND = "HKQuantityTypeIdentifierAppleStandTime"
FLIGHTS = "HKQuantityTypeIdentifierFlightsClimbed"

BIG_BYTES = 200 * 1024 * 1024
MEM_LIMIT_MB = 100.0


def read_jsonl(path):
    with open(path, encoding="utf-8") as f:
        return [json.loads(line) for line in f if line.strip()]


def read_json(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


class Base(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory(prefix="health_export_test_")
        self.tmp = self._tmp.name
        self.out = os.path.join(self.tmp, "out")

    def tearDown(self):
        self._tmp.cleanup()

    def xml(self, body_lines, name="export.xml"):
        return fixtures.write_xml(os.path.join(self.tmp, name), body_lines)

    def samples(self, type_name):
        return read_jsonl(os.path.join(self.out, "samples", type_name + ".jsonl"))

    def daily(self):
        return read_json(os.path.join(self.out, "daily.json"))

    def manifest(self):
        return read_json(os.path.join(self.out, "manifest.json"))


class HandwrittenXmlTest(Base):
    """tests/data/handwritten.xml：基本解析、UTC 轉換、略過計數。"""

    def setUp(self):
        super().setUp()
        self.src = os.path.join(HERE, "data", "handwritten.xml")
        health_export.convert(self.src, self.out)

    def test_step_sample_fields_and_utc(self):
        rows = self.samples(STEPS)
        self.assertEqual(len(rows), 1)
        self.assertEqual(list(rows[0].keys()), ["start", "end", "value", "unit", "source"])
        self.assertEqual(rows[0]["start"], "2026-12-01T00:15:00Z")
        self.assertEqual(rows[0]["end"], "2026-12-01T00:20:00Z")
        self.assertEqual(rows[0]["value"], 500.0)
        self.assertEqual(rows[0]["unit"], "count")
        self.assertEqual(rows[0]["source"], "iPhone")

    def test_heart_rate_sample(self):
        rows = self.samples(HEART)
        self.assertEqual(rows[0]["value"], 72.0)
        self.assertEqual(rows[0]["unit"], "count/min")
        self.assertEqual(rows[0]["source"], "Apple Watch")

    def test_skipped_type_counted(self):
        m = self.manifest()
        self.assertEqual(m["skipped_types"], {"HKQuantityTypeIdentifierBodyMass": 1})
        self.assertEqual(m["skipped_total"], 1)
        self.assertEqual(m["types"][STEPS]["count"], 1)

    def test_manifest_time_range(self):
        m = self.manifest()
        self.assertEqual(m["types"][STEPS]["start_min"], "2026-12-01T00:15:00Z")
        self.assertEqual(m["types"][STEPS]["end_max"], "2026-12-01T00:20:00Z")

    def test_empty_types_still_have_files(self):
        for t in health_export.WANTED_TYPES:
            self.assertTrue(os.path.exists(os.path.join(self.out, "samples", t + ".jsonl")))


class TimezoneTest(Base):
    """跨時區與跨午夜。"""

    def test_same_instant_two_offsets(self):
        # 同一個 UTC 瞬間，兩個來源、兩個當地日期：兩筆都要留著。
        src = self.xml([
            fixtures.record(STEPS, "2026-12-01 08:15:00 +0800", "2026-12-01 08:20:00 +0800",
                            "500", source="iPhone"),
            fixtures.record(STEPS, "2026-11-30 19:15:00 -0500", "2026-11-30 19:20:00 -0500",
                            "500", source="Apple Watch"),
        ])
        health_export.convert(src, self.out)
        rows = self.samples(STEPS)
        self.assertEqual(len(rows), 2)
        self.assertEqual({r["start"] for r in rows}, {"2026-12-01T00:15:00Z"})
        self.assertEqual({r["source"] for r in rows}, {"iPhone", "Apple Watch"})
        d = self.daily()
        self.assertEqual(sorted(d.keys()), ["2026-11-30", "2026-12-01"])

    def test_local_date_not_utc_date(self):
        # 當地 12-02 00:30，UTC 是 12-01 16:30：分日必須用當地日期。
        src = self.xml([
            fixtures.record(STEPS, "2026-12-02 00:30:00 +0800", "2026-12-02 00:35:00 +0800", "800"),
        ])
        health_export.convert(src, self.out)
        rows = self.samples(STEPS)
        self.assertEqual(rows[0]["start"], "2026-12-01T16:30:00Z")
        d = self.daily()
        self.assertEqual(list(d.keys()), ["2026-12-02"])
        self.assertEqual(d["2026-12-02"][STEPS]["sum"], 800.0)

    def test_cross_midnight_sample_goes_to_start_day(self):
        # 23:50 -> 次日 00:10：整筆歸 start 的當地日期，不拆分。
        src = self.xml([
            fixtures.record(STEPS, "2026-12-01 23:50:00 +0800", "2026-12-02 00:10:00 +0800", "1000"),
        ])
        health_export.convert(src, self.out)
        rows = self.samples(STEPS)
        self.assertEqual(rows[0]["start"], "2026-12-01T15:50:00Z")
        self.assertEqual(rows[0]["end"], "2026-12-01T16:10:00Z")
        d = self.daily()
        self.assertEqual(list(d.keys()), ["2026-12-01"])
        self.assertEqual(d["2026-12-01"][STEPS]["sum"], 1000.0)
        self.assertEqual(d["2026-12-01"][STEPS]["count"], 1)


class DuplicateTest(Base):
    def test_exact_duplicate_keeps_one(self):
        line = fixtures.record(STEPS, "2026-12-01 08:15:00 +0800",
                               "2026-12-01 08:20:00 +0800", "500")
        other = fixtures.record(STEPS, "2026-12-01 09:15:00 +0800",
                                "2026-12-01 09:20:00 +0800", "300")
        src = self.xml([line, other, line])
        health_export.convert(src, self.out)
        self.assertEqual(len(self.samples(STEPS)), 2)
        self.assertEqual(self.manifest()["duplicates_removed"], 1)
        self.assertEqual(self.daily()["2026-12-01"][STEPS]["sum"], 800.0)

    def test_same_value_different_source_is_kept(self):
        # 多來源重疊：不去重、不挑來源。
        a = fixtures.record(STEPS, "2026-12-01 08:15:00 +0800", "2026-12-01 08:20:00 +0800",
                            "500", source="iPhone")
        b = fixtures.record(STEPS, "2026-12-01 08:15:00 +0800", "2026-12-01 08:20:00 +0800",
                            "500", source="Apple Watch")
        src = self.xml([a, b])
        health_export.convert(src, self.out)
        rows = self.samples(STEPS)
        self.assertEqual(len(rows), 2)
        self.assertEqual(self.manifest()["duplicates_removed"], 0)
        self.assertEqual(self.daily()["2026-12-01"][STEPS]["sum"], 1000.0)


class WindowTest(Base):
    def setUp(self):
        super().setUp()
        self.src = self.xml([
            fixtures.record(STEPS, "2026-10-31 23:00:00 +0800", "2026-10-31 23:05:00 +0800", "1"),
            fixtures.record(STEPS, "2026-11-01 00:00:00 +0800", "2026-11-01 00:05:00 +0800", "2"),
            fixtures.record(STEPS, "2026-12-13 23:59:00 +0800", "2026-12-13 23:59:30 +0800", "3"),
            fixtures.record(STEPS, "2026-12-14 00:00:00 +0800", "2026-12-14 00:05:00 +0800", "4"),
            fixtures.workout("2026-10-31 07:00:00 +0800", "2026-10-31 07:30:00 +0800"),
            fixtures.workout("2026-12-13 07:00:00 +0800", "2026-12-13 07:30:00 +0800"),
            fixtures.summary("2026-10-31"),
            fixtures.summary("2026-12-13"),
        ])

    def test_window_is_inclusive_on_local_date(self):
        from datetime import date
        health_export.convert(self.src, self.out, date(2026, 11, 1), date(2026, 12, 13))
        values = [r["value"] for r in self.samples(STEPS)]
        self.assertEqual(values, [2.0, 3.0])
        self.assertEqual(sorted(self.daily().keys()), ["2026-11-01", "2026-12-13"])
        # 窗外：2 筆 Record + 1 個 Workout + 1 個 ActivitySummary。
        self.assertEqual(self.manifest()["out_of_window"], 4)

    def test_no_window_keeps_everything(self):
        health_export.convert(self.src, self.out)
        self.assertEqual(len(self.samples(STEPS)), 4)
        self.assertEqual(self.manifest()["out_of_window"], 0)


class UnitTest(Base):
    """原單位保留，不做任何換算。"""

    def test_units_and_values_unchanged(self):
        src = self.xml([
            fixtures.record(DIST, "2026-12-01 08:00:00 +0800", "2026-12-01 08:10:00 +0800",
                            "1.25", unit="km"),
            fixtures.record(ENERGY, "2026-12-01 08:00:00 +0800", "2026-12-01 08:10:00 +0800",
                            "12.5", unit="kcal"),
            fixtures.record(BASAL, "2026-12-01 08:00:00 +0800", "2026-12-01 08:10:00 +0800",
                            "60", unit="kcal"),
            fixtures.record(EXERCISE, "2026-12-01 08:00:00 +0800", "2026-12-01 08:10:00 +0800",
                            "10", unit="min"),
            fixtures.record(STAND, "2026-12-01 08:00:00 +0800", "2026-12-01 08:10:00 +0800",
                            "1", unit="hr"),
            fixtures.record(FLIGHTS, "2026-12-01 08:00:00 +0800", "2026-12-01 08:10:00 +0800",
                            "3", unit="count"),
        ])
        health_export.convert(src, self.out)
        expect = {
            DIST: (1.25, "km"),
            ENERGY: (12.5, "kcal"),
            BASAL: (60.0, "kcal"),
            EXERCISE: (10.0, "min"),
            STAND: (1.0, "hr"),
            FLIGHTS: (3.0, "count"),
        }
        for t, (value, unit) in expect.items():
            rows = self.samples(t)
            self.assertEqual(rows[0]["value"], value, t)
            self.assertEqual(rows[0]["unit"], unit, t)
        d = self.daily()["2026-12-01"]
        self.assertEqual(d[DIST]["unit"], "km")
        self.assertEqual(d[DIST]["sum"], 1.25)


class DailyTest(Base):
    def test_heart_rate_min_avg_max(self):
        rows = [
            fixtures.record(HEART, "2026-12-01 08:00:00 +0800", "2026-12-01 08:00:10 +0800",
                            "60", unit="count/min"),
            fixtures.record(HEART, "2026-12-01 09:00:00 +0800", "2026-12-01 09:00:10 +0800",
                            "80", unit="count/min"),
            fixtures.record(HEART, "2026-12-01 10:00:00 +0800", "2026-12-01 10:00:10 +0800",
                            "100", unit="count/min"),
            fixtures.record(STEPS, "2026-12-01 08:00:00 +0800", "2026-12-01 08:10:00 +0800", "500"),
            fixtures.record(STEPS, "2026-12-01 09:00:00 +0800", "2026-12-01 09:10:00 +0800", "300"),
        ]
        health_export.convert(self.xml(rows), self.out)
        d = self.daily()["2026-12-01"]
        self.assertEqual(d[HEART], {"count": 3, "unit": "count/min",
                                    "min": 60.0, "avg": 80.0, "max": 100.0})
        self.assertNotIn("sum", d[HEART])
        self.assertEqual(d[STEPS], {"count": 2, "unit": "count", "sum": 800.0})


class WorkoutAndSummaryTest(Base):
    def setUp(self):
        super().setUp()
        src = self.xml([
            fixtures.workout("2026-12-01 07:00:00 +0800", "2026-12-01 07:30:30 +0800"),
            fixtures.summary("2026-12-01"),
        ])
        health_export.convert(src, self.out)

    def test_workouts(self):
        w = read_json(os.path.join(self.out, "workouts.json"))
        self.assertEqual(len(w), 1)
        self.assertEqual(w[0]["start"], "2026-11-30T23:00:00Z")
        self.assertEqual(w[0]["end"], "2026-11-30T23:30:30Z")
        self.assertEqual(w[0]["workoutActivityType"], "HKWorkoutActivityTypeRunning")
        self.assertEqual(w[0]["duration"], 30.5)
        self.assertEqual(w[0]["durationUnit"], "min")
        self.assertEqual(w[0]["totalEnergyBurned"], 250.5)
        self.assertEqual(w[0]["sourceName"], "Apple Watch")
        self.assertNotIn("startDate", w[0])

    def test_activity_summaries(self):
        s = read_json(os.path.join(self.out, "activity_summaries.json"))
        self.assertEqual(len(s), 1)
        self.assertEqual(s[0]["dateComponents"], "2026-12-01")
        self.assertEqual(s[0]["activeEnergyBurned"], 450.5)
        self.assertEqual(s[0]["activeEnergyBurnedUnit"], "kcal")
        self.assertEqual(s[0]["appleStandHours"], 12.0)

    def test_manifest_counts(self):
        m = self.manifest()
        self.assertEqual(m["workouts"]["count"], 1)
        self.assertEqual(m["activity_summaries"]["count"], 1)
        self.assertEqual(m["activity_summaries"]["date_min"], "2026-12-01")


class ZipInputTest(Base):
    def test_zip_and_xml_give_same_samples(self):
        xml = os.path.join(HERE, "data", "handwritten.xml")
        zip_path = fixtures.make_zip(xml, os.path.join(self.tmp, "export.zip"))
        out_xml = os.path.join(self.tmp, "out_xml")
        out_zip = os.path.join(self.tmp, "out_zip")
        health_export.convert(xml, out_xml)
        m = health_export.convert(zip_path, out_zip)
        self.assertEqual(m["input"]["kind"], "zip")
        self.assertEqual(m["input"]["member"], "apple_health_export/export.xml")
        for t in health_export.WANTED_TYPES:
            a = read_jsonl(os.path.join(out_xml, "samples", t + ".jsonl"))
            b = read_jsonl(os.path.join(out_zip, "samples", t + ".jsonl"))
            self.assertEqual(a, b, t)
        self.assertEqual(read_json(os.path.join(out_xml, "daily.json")),
                         read_json(os.path.join(out_zip, "daily.json")))


class ManifestTest(Base):
    def test_output_sha256(self):
        src = self.xml([
            fixtures.record(STEPS, "2026-12-01 08:15:00 +0800", "2026-12-01 08:20:00 +0800", "500"),
            fixtures.workout("2026-12-01 07:00:00 +0800", "2026-12-01 07:30:00 +0800"),
            fixtures.summary("2026-12-01"),
        ])
        m = health_export.convert(src, self.out)
        self.assertIn("daily.json", m["outputs"])
        self.assertIn("workouts.json", m["outputs"])
        self.assertIn("activity_summaries.json", m["outputs"])
        self.assertEqual(len(m["outputs"]), len(health_export.WANTED_TYPES) + 3)
        for rel, digest in m["outputs"].items():
            self.assertEqual(health_export.sha256_file(os.path.join(self.out, rel)), digest, rel)
        for t in health_export.WANTED_TYPES:
            self.assertEqual(m["types"][t]["file"], "samples/" + t + ".jsonl")
            self.assertEqual(m["types"][t]["sha256"],
                             m["outputs"]["samples/" + t + ".jsonl"])
        self.assertNotIn("manifest.json", m["outputs"])


class CliTest(Base):
    def run_cli(self, *args):
        return subprocess.run([sys.executable, TOOL] + list(args),
                              capture_output=True, text=True)

    def test_cli_zip(self):
        xml = os.path.join(HERE, "data", "handwritten.xml")
        zip_path = fixtures.make_zip(xml, os.path.join(self.tmp, "export.zip"))
        r = self.run_cli("--in", zip_path, "--out", self.out,
                         "--from", "2026-11-01", "--to", "2026-12-13")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("HKQuantityTypeIdentifierStepCount", r.stdout)
        self.assertTrue(os.path.exists(os.path.join(self.out, "manifest.json")))

    def test_cli_rejects_reversed_window(self):
        xml = os.path.join(HERE, "data", "handwritten.xml")
        r = self.run_cli("--in", xml, "--out", self.out,
                         "--from", "2026-12-13", "--to", "2026-11-01")
        self.assertEqual(r.returncode, 2)


class MemoryTest(Base):
    """200 MB 合成檔：子行程的記憶體峰值必須 < 100 MB。"""

    def test_peak_rss_under_100mb(self):
        big = os.path.join(self.tmp, "big.xml")
        total, wanted, skipped = fixtures.write_big_xml(big, BIG_BYTES)
        size_mb = os.path.getsize(big) / (1024 * 1024)
        self.assertGreaterEqual(size_mb, 199.0)

        r = subprocess.run([sys.executable, TOOL, "--in", big, "--out", self.out],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)

        ru = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
        peak_mb = ru / (1024 * 1024) if sys.platform == "darwin" else ru / 1024.0
        print("[memory] 合成檔 %.1f MB，%d 筆 Record；子行程 RSS 峰值 %.1f MB（上限 %.0f MB）"
              % (size_mb, total, peak_mb, MEM_LIMIT_MB), flush=True)

        self.assertLess(peak_mb, MEM_LIMIT_MB)

        kept = 0
        for t in health_export.WANTED_TYPES:
            with open(os.path.join(self.out, "samples", t + ".jsonl"), encoding="utf-8") as f:
                kept += sum(1 for _ in f)
        self.assertEqual(kept, wanted)
        m = self.manifest()
        self.assertEqual(m["skipped_total"], skipped)
        self.assertEqual(m["duplicates_removed"], 0)


class IdempotencyAndValidationTest(Base):
    def test_parse_ts_rejects_invalid_tz_sign(self):
        with self.assertRaises(ValueError):
            health_export.parse_ts("2026-12-01 08:15:00 x0800")

    def _run_cli(self, *args):
        return subprocess.run(
            [sys.executable, TOOL, *args], capture_output=True, text=True)

    def test_same_out_dir_rerun_is_idempotent(self):
        xml = os.path.join(HERE, "data", "handwritten.xml")
        r1 = self._run_cli("--in", xml, "--out", self.out,
                           "--from", "2026-11-01", "--to", "2026-12-13")
        self.assertEqual(r1.returncode, 0, r1.stderr)
        snap1 = {}
        for root, _dirs, files in os.walk(self.out):
            for name in files:
                p = os.path.join(root, name)
                with open(p, "rb") as f:
                    snap1[os.path.relpath(p, self.out)] = f.read()

        r2 = self._run_cli("--in", xml, "--out", self.out,
                           "--from", "2026-11-01", "--to", "2026-12-13")
        self.assertEqual(r2.returncode, 0, r2.stderr)
        snap2 = {}
        for root, _dirs, files in os.walk(self.out):
            for name in files:
                p = os.path.join(root, name)
                with open(p, "rb") as f:
                    snap2[os.path.relpath(p, self.out)] = f.read()
        self.assertEqual(snap1, snap2)

    def test_narrower_rerun_truncates_empty_sample_files(self):
        xml = os.path.join(HERE, "data", "handwritten.xml")
        r1 = self._run_cli("--in", xml, "--out", self.out,
                           "--from", "2026-11-01", "--to", "2026-12-13")
        self.assertEqual(r1.returncode, 0, r1.stderr)
        step_file = os.path.join(
            self.out, "samples", "HKQuantityTypeIdentifierStepCount.jsonl")
        self.assertGreater(os.path.getsize(step_file), 0)

        r2 = self._run_cli("--in", xml, "--out", self.out,
                           "--from", "2027-01-01", "--to", "2027-01-02")
        self.assertEqual(r2.returncode, 0, r2.stderr)
        self.assertEqual(os.path.getsize(step_file), 0)


if __name__ == "__main__":
    unittest.main()
