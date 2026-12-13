# -*- coding: utf-8 -*-
"""sync_calendar.py 的測試（工單 WO-M3）。

測試資料全部是 tests/fixtures/*.ics 內手寫的假資料，不讀任何真實行事曆或個資。
"""

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SCRIPT = os.path.join(ROOT, "sync_calendar.py")
FIXTURES = os.path.join(HERE, "fixtures")

if ROOT not in sys.path:
    sys.path.insert(0, ROOT)

import sync_calendar  # noqa: E402

WINDOW_FROM = "2026-11-13"
WINDOW_TO = "2027-12-13"
FIXED_TIME = "2026-01-01T00:00:00Z"

EXPECTED_SUMMARY = "這是一個很長的摘要，用來測試 RFC 5545 的折行，會把同一個屬性值折成多行"
EXPECTED_DESCRIPTION = (
    "第一段說明文字，接下來還有很長的內容需要被折行處理，"
    "才能驗證解析器在讀回之後可以完整還原整個屬性值，不會遺失任何字元。"
)


def fixture(name):
    return os.path.join(FIXTURES, name)


def run_cli(inputs, out_dir, extra=()):
    command = [sys.executable, SCRIPT, "--in"] + list(inputs) + [
        "--out", out_dir,
        "--from", WINDOW_FROM,
        "--to", WINDOW_TO,
    ] + list(extra)
    return subprocess.run(command, capture_output=True, text=True)


class CliTestCase(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="sync-calendar-test-")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.out = os.path.join(self.tmp, "out")

    def sync(self, fixtures, extra=(), out=None):
        target = out or self.out
        result = run_cli([fixture(name) for name in fixtures], target, extra)
        self.assertEqual(result.returncode, 0, msg=result.stderr)
        return result

    def read_bytes(self, name, out=None):
        with open(os.path.join(out or self.out, name), "rb") as handle:
            return handle.read()

    def ics_text(self, name):
        return self.read_bytes(name).decode("utf-8")

    def unfolded(self, name):
        return sync_calendar.unfold_lines(self.ics_text(name))

    def manifest(self, out=None):
        return json.loads(self.read_bytes("manifest.json", out).decode("utf-8"))

    def uids(self, name):
        return [line[4:].strip() for line in self.unfolded(name) if line.startswith("UID:")]

    def values(self, name, prop):
        prefix = prop + ":"
        return [line[len(prefix):] for line in self.unfolded(name) if line.startswith(prefix)]

    def vevent_count(self, name):
        return sum(1 for line in self.unfolded(name) if line == "BEGIN:VEVENT")


class ParserTests(unittest.TestCase):
    def test_unfold_and_refold_roundtrip(self):
        line = "DESCRIPTION:" + "甲" * 60
        parts = sync_calendar.fold_line(line)
        self.assertGreater(len(parts), 1)
        for part in parts:
            self.assertLessEqual(len(part.encode("utf-8")), 75)
        self.assertEqual(sync_calendar.unfold_lines("\r\n".join(parts)), [line])

    def test_fold_never_splits_multibyte_character(self):
        line = "SUMMARY:" + "あ" * 100
        joined = "".join(
            part if index == 0 else part[1:]
            for index, part in enumerate(sync_calendar.fold_line(line))
        )
        self.assertEqual(joined, line)

    def test_split_property_with_quoted_parameter(self):
        name, params, value = sync_calendar.split_property(
            'DTSTART;TZID="Foo:Bar":20261120T090000')
        self.assertEqual(name, "DTSTART")
        self.assertEqual(sync_calendar.param_map(params)["TZID"], "Foo:Bar")
        self.assertEqual(value, "20261120T090000")

    def test_parse_multiple_vcalendars(self):
        text = (
            "BEGIN:VCALENDAR\r\n"
            "BEGIN:VEVENT\r\n"
            "UID:a@example.invalid\r\n"
            "END:VEVENT\r\n"
            "END:VCALENDAR\r\n"
            "BEGIN:VCALENDAR\r\n"
            "END:VCALENDAR\r\n"
        )
        roots = sync_calendar.parse_components(sync_calendar.unfold_lines(text))
        self.assertEqual([root.name for root in roots], ["VCALENDAR", "VCALENDAR"])
        self.assertEqual(len(roots[0].children), 1)

    def test_safe_filename(self):
        self.assertEqual(sync_calendar.safe_filename("工作/私人 2026"), "2026")
        traversal = sync_calendar.safe_filename("../../../etc/passwd")
        self.assertNotIn("/", traversal)
        self.assertFalse(traversal.startswith("."))
        self.assertEqual(sync_calendar.safe_filename("   "), "calendar")


class LineFoldingTests(CliTestCase):
    def test_folded_properties_are_preserved(self):
        self.sync(["folding.ics"])
        self.assertEqual(self.values("Folding.ics", "SUMMARY"), [EXPECTED_SUMMARY])
        self.assertEqual(self.values("Folding.ics", "DESCRIPTION"), [EXPECTED_DESCRIPTION])
        self.assertEqual(self.manifest()["calendars"][0]["event_count"], 1)

    def test_output_uses_crlf_and_75_octet_lines(self):
        self.sync(["folding.ics"])
        data = self.read_bytes("Folding.ics")
        self.assertIn(b"\r\n", data)
        self.assertNotIn(b"\n", data.replace(b"\r\n", b""))
        for line in data.decode("utf-8").split("\r\n"):
            self.assertLessEqual(len(line.encode("utf-8")), 75)
        self.assertTrue(any(line.startswith(" ") for line in data.decode("utf-8").split("\r\n")))


class AllDayTests(CliTestCase):
    def test_all_day_events_use_window_rules(self):
        self.sync(["allday.ics"])
        self.assertEqual(
            self.uids("AllDay.ics"),
            ["allday-in@example.invalid", "allday-span@example.invalid"],
        )


class TimezoneTests(CliTestCase):
    def test_vtimezone_preserved_and_tzid_converted(self):
        try:
            from zoneinfo import ZoneInfo
            ZoneInfo("Asia/Taipei")
        except Exception:
            self.skipTest("zoneinfo 無法解析 Asia/Taipei")
        result = self.sync(["timezone.ics"])
        self.assertEqual(
            self.uids("Timezone.ics"),
            ["tz-taipei@example.invalid", "tz-custom@example.invalid"],
        )
        text = self.ics_text("Timezone.ics")
        self.assertIn("BEGIN:VTIMEZONE", text)
        self.assertIn("TZID:Asia/Taipei", text)
        self.assertIn("TZID:Custom/Zone", text)
        self.assertIn("無法解析 TZID", result.stderr)


class RecurrenceTests(CliTestCase):
    def test_rrule_exdate_recurrence_id_kept_without_expansion(self):
        self.sync(["recurrence.ics"])
        lines = self.unfolded("Recurrence.ics")
        self.assertIn("RRULE:FREQ=WEEKLY;BYDAY=MO;UNTIL=20270601T000000Z", lines)
        self.assertIn("EXDATE:20261207T090000Z", lines)
        self.assertIn("RECURRENCE-ID:20261123T090000Z", lines)
        self.assertIn("RECURRENCE-ID:20270608T090000Z", lines)
        self.assertEqual(
            self.uids("Recurrence.ics"),
            [
                "weekly-a@example.invalid",
                "weekly-a@example.invalid",
                "weekly-b@example.invalid",
                "weekly-b@example.invalid",
            ],
        )
        self.assertEqual(self.vevent_count("Recurrence.ics"), 4)
        self.assertNotIn("ended@example.invalid", self.uids("Recurrence.ics"))
        self.assertNotIn("future@example.invalid", self.uids("Recurrence.ics"))


class WindowTests(CliTestCase):
    def test_events_outside_window_are_filtered(self):
        self.sync(["outofwindow.ics"])
        self.assertEqual(
            self.uids("OutWindow.ics"),
            [
                "inside@example.invalid",
                "boundary-start@example.invalid",
                "spanning@example.invalid",
            ],
        )


class DuplicateUidTests(CliTestCase):
    def test_duplicate_uid_keeps_newest_last_modified(self):
        result = self.sync(["dupuid.ics"])
        self.assertEqual(
            self.uids("DupUID.ics"),
            ["dup@example.invalid", "dup@example.invalid", "dup2@example.invalid"],
        )
        summaries = self.values("DupUID.ics", "SUMMARY")
        self.assertIn("新版", summaries)
        self.assertNotIn("舊版", summaries)
        self.assertIn("例外", summaries)
        self.assertIn("第一筆", summaries)
        self.assertNotIn("第二筆", summaries)
        self.assertIn("dup@example.invalid", result.stderr)
        self.assertIn("dup2@example.invalid", result.stderr)


class CalendarSplitTests(CliTestCase):
    def test_two_calendars_and_filename_fallback(self):
        self.sync(["twocalendars.ics", "noname.ics"])
        manifest = self.manifest()
        self.assertEqual([entry["name"] for entry in manifest["calendars"]],
                         ["Home", "Work", "noname"])
        self.assertEqual([entry["file"] for entry in manifest["calendars"]],
                         ["Home.ics", "Work.ics", "noname.ics"])
        colors = dict((entry["name"], entry["color"]) for entry in manifest["calendars"])
        self.assertEqual(colors["Work"], "#FF0000")
        self.assertIsNone(colors["Home"])
        self.assertIsNone(colors["noname"])
        for entry in manifest["calendars"]:
            self.assertTrue(os.path.exists(os.path.join(self.out, entry["file"])))
        self.assertEqual(self.uids("Work.ics"), ["work-1@example.invalid"])
        self.assertEqual(self.uids("Home.ics"), ["home-1@example.invalid"])
        self.assertEqual(self.uids("noname.ics"), ["noname-1@example.invalid"])

    def test_unsafe_calendar_name_becomes_safe_filename(self):
        self.sync(["unsafename.ics"])
        entry = self.manifest()["calendars"][0]
        self.assertEqual(entry["name"], "工作/私人 2026")
        self.assertRegex(entry["file"], r"^[A-Za-z0-9._-]+\.ics$")
        self.assertNotIn("/", entry["file"])


class ManifestTests(CliTestCase):
    def test_manifest_fields_and_sha256(self):
        self.sync(["twocalendars.ics"])
        manifest = self.manifest()
        self.assertEqual(manifest["window"], {"from": WINDOW_FROM, "to": WINDOW_TO})
        self.assertRegex(manifest["generated_at"], r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$")
        for entry in manifest["calendars"]:
            self.assertEqual(sorted(entry.keys()),
                             ["color", "event_count", "file", "name", "sha256"])
            data = self.read_bytes(entry["file"])
            self.assertEqual(hashlib.sha256(data).hexdigest(), entry["sha256"])
            self.assertEqual(self.vevent_count(entry["file"]), entry["event_count"])

    def test_fixed_time_rerun_is_byte_identical(self):
        inputs = ["twocalendars.ics", "noname.ics", "recurrence.ics"]
        other = os.path.join(self.tmp, "out2")
        self.sync(inputs, ["--fixed-time", FIXED_TIME])
        self.sync(inputs, ["--fixed-time", FIXED_TIME], out=other)
        names = sorted(os.listdir(self.out))
        self.assertEqual(names, sorted(os.listdir(other)))
        for name in names:
            self.assertEqual(self.read_bytes(name), self.read_bytes(name, out=other))
        self.assertEqual(self.manifest()["generated_at"], FIXED_TIME)

    def test_rerun_without_fixed_time_differs_only_in_generated_at(self):
        inputs = ["twocalendars.ics", "noname.ics"]
        other = os.path.join(self.tmp, "out2")
        self.sync(inputs, ["--fixed-time", FIXED_TIME])
        self.sync(inputs, out=other)
        for name in sorted(os.listdir(self.out)):
            if name == "manifest.json":
                continue
            self.assertEqual(self.read_bytes(name), self.read_bytes(name, out=other))
        first = self.manifest()
        second = self.manifest(out=other)
        first.pop("generated_at")
        second.pop("generated_at")
        self.assertEqual(first, second)


class EdgeCaseAndIdempotencyTests(CliTestCase):
    def _write_ics(self, name, content):
        path = os.path.join(self.tmp, name)
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(content)
        return path

    def test_filename_collision_appends_suffix(self):
        ics_a = self._write_ics(
            "a.ics",
            "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nX-WR-CALNAME:Work!\r\n"
            "BEGIN:VEVENT\r\nUID:u1\r\nDTSTART:20261201T100000Z\r\nDTEND:20261201T110000Z\r\n"
            "SUMMARY:A\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n",
        )
        ics_b = self._write_ics(
            "b.ics",
            "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nX-WR-CALNAME:Work?\r\n"
            "BEGIN:VEVENT\r\nUID:u2\r\nDTSTART:20261202T100000Z\r\nDTEND:20261202T110000Z\r\n"
            "SUMMARY:B\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n",
        )
        proc = subprocess.run(
            [
                sys.executable, SCRIPT,
                "--in", ics_a, ics_b,
                "--out", self.out,
                "--from", WINDOW_FROM, "--to", WINDOW_TO,
                "--fixed-time", FIXED_TIME,
            ],
            capture_output=True, text=True, check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        files = sorted(c["file"] for c in self.manifest()["calendars"])
        self.assertEqual(files, ["Work_-2.ics", "Work_.ics"])

    def test_same_out_dir_rerun_is_idempotent(self):
        inputs = ["twocalendars.ics", "noname.ics"]
        self.sync(inputs, ["--fixed-time", FIXED_TIME])
        first_files = {
            name: self.read_bytes(name) for name in sorted(os.listdir(self.out))
        }
        self.sync(inputs, ["--fixed-time", FIXED_TIME])
        second_files = {
            name: self.read_bytes(name) for name in sorted(os.listdir(self.out))
        }
        self.assertEqual(first_files, second_files)

    def test_duration_rdate_and_vtodo_warnings(self):
        ics = self._write_ics(
            "edge.ics",
            "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nX-WR-CALNAME:Edge\r\n"
            "BEGIN:VTODO\r\nUID:todo-1\r\nSUMMARY:Ignored\r\nEND:VTODO\r\n"
            "BEGIN:VEVENT\r\nUID:dur-1\r\nDTSTART:20261205T090000Z\r\nDURATION:PT1H\r\n"
            "SUMMARY:Duration Event\r\nEND:VEVENT\r\n"
            "BEGIN:VEVENT\r\nUID:rdate-1\r\nDTSTART:20261206T090000Z\r\n"
            "RDATE:20261207T090000Z\r\nSUMMARY:Rdate Event\r\nEND:VEVENT\r\n"
            "END:VCALENDAR\r\n",
        )
        proc = subprocess.run(
            [
                sys.executable, SCRIPT,
                "--in", ics,
                "--out", self.out,
                "--from", WINDOW_FROM, "--to", WINDOW_TO,
            ],
            capture_output=True, text=True, check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("VTODO", proc.stderr)
        self.assertIn("DURATION", proc.stderr)
        self.assertIn("RDATE", proc.stderr)
        self.assertEqual(self.uids("Edge.ics"), ["dur-1", "rdate-1"])

    def test_invalid_cli_args_return_exit_2(self):
        proc = subprocess.run(
            [
                sys.executable, SCRIPT,
                "--in", os.path.join(FIXTURES, "noname.ics"),
                "--out", self.out,
                "--from", "2026-12-01", "--to", "2026-12-01",
            ],
            capture_output=True, text=True, check=False,
        )
        self.assertEqual(proc.returncode, 2)

        proc2 = subprocess.run(
            [
                sys.executable, SCRIPT,
                "--in", os.path.join(self.tmp, "missing.ics"),
                "--out", self.out,
                "--from", WINDOW_FROM, "--to", WINDOW_TO,
            ],
            capture_output=True, text=True, check=False,
        )
        self.assertEqual(proc2.returncode, 2)


if __name__ == "__main__":
    unittest.main()
