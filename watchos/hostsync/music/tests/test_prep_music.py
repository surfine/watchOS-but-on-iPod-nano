#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""prep_music.py 的單元測試（全用合成資料，不碰真實音樂）。"""

import errno
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
TOOL = os.path.join(ROOT, "prep_music.py")
sys.path.insert(0, ROOT)
sys.path.insert(0, HERE)

import prep_music  # noqa: E402
import fixtures    # noqa: E402


class PureHelperTests(unittest.TestCase):
    def test_uuid_from_sha256_is_deterministic_v5_layout(self):
        digest = hashlib.sha256(b"synthetic-audio-bytes").digest()
        u1 = prep_music.uuid_from_sha256(digest)
        u2 = prep_music.uuid_from_sha256(digest)
        self.assertEqual(u1, u2)
        self.assertRegex(u1, r"^[0-9a-f]{8}-[0-9a-f]{4}-5[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$")

    def test_parse_int_and_year(self):
        self.assertEqual(prep_music.parse_int("3/12"), 3)
        self.assertEqual(prep_music.parse_int("07"), 7)
        self.assertIsNone(prep_music.parse_int(""))
        self.assertIsNone(prep_music.parse_int("abc"))

        self.assertEqual(prep_music.parse_year({"year": "2020", "date": "2019-01-01"}), 2020)
        self.assertEqual(prep_music.parse_year({"date": "2019-05-06"}), 2019)
        self.assertIsNone(prep_music.parse_year({"date": "abcd"}))

    def test_reason_text_normalizes_addresses_and_dedups(self):
        raw = "line @ 0x7ff81234abcd\nline @ 0x7ff899990000\nalpha"
        self.assertEqual(prep_music.reason_text(raw), "alpha; line @ 0xXXXX")

    def test_drm_reason_detection(self):
        self.assertEqual(
            prep_music.drm_reason({"streams": [{"codec_name": "drms"}]}),
            "codec=drms",
        )
        self.assertEqual(
            prep_music.drm_reason({"format": {"tags": {"iTunSMPB_Encrypt": "1"}}, "streams": []}),
            "標籤 iTunSMPB_Encrypt",
        )
        self.assertEqual(
            prep_music.drm_reason({"streams": []}, "Stream is encrypted"),
            "ffprobe 訊息含 encrypted",
        )
        self.assertIsNone(prep_music.drm_reason({"streams": [{"codec_name": "aac"}]}))

    def test_decide_action(self):
        self.assertEqual(prep_music.decide_action(".mp3", {"codec_name": "mp3"})[0], "copy")
        self.assertEqual(prep_music.decide_action(".m4a", {"codec_name": "aac", "profile": "LC"})[0], "copy")
        self.assertEqual(prep_music.decide_action(".m4a", {"codec_name": "aac", "profile": "HE-AAC"})[0], "transcode")
        self.assertEqual(prep_music.decide_action(".flac", {"codec_name": "flac"})[0], "transcode")
        self.assertEqual(prep_music.decide_action(".wav", {"codec_name": "pcm_s16le"})[0], "transcode")


class SameOutDirIdempotencyTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="test_prep_music_")
        self.src = os.path.join(self.tmp, "src")
        self.out = os.path.join(self.tmp, "out")
        os.makedirs(self.src)
        fixtures.make_track(
            os.path.join(self.src, "tone.wav"),
            ["-c:a", "pcm_s16le"],
            metadata={"title": "Tone", "artist": "Synth", "album": "Test"},
            frequency=440, duration=1, sample_rate=44100, channels=2,
        )

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_same_out_dir_rerun_is_idempotent(self):
        cmd = [sys.executable, TOOL, "--in", self.src, "--out", self.out, "--fixed-time"]
        r1 = subprocess.run(cmd, capture_output=True, text=True, check=False)
        self.assertEqual(r1.returncode, 0, r1.stderr)
        with open(os.path.join(self.out, "manifest.json"), "rb") as f:
            m1 = f.read()

        r2 = subprocess.run(cmd, capture_output=True, text=True, check=False)
        self.assertEqual(r2.returncode, 0, r2.stderr)
        with open(os.path.join(self.out, "manifest.json"), "rb") as f:
            m2 = f.read()

        self.assertEqual(m1, m2)
        self.assertIn("其中 1 個輸出已存在且內容相同，未覆寫", r2.stdout)

    def test_move_file_handles_exdev(self):
        src = os.path.join(self.tmp, "src_exdev.bin")
        dst = os.path.join(self.tmp, "dst_exdev.bin")
        with open(src, "wb") as f:
            f.write(b"exdev-music-payload")

        real_replace = os.replace
        calls = {"n": 0}

        def fake_replace(a, b):
            calls["n"] += 1
            if calls["n"] == 1:
                raise OSError(errno.EXDEV, "Cross-device link")
            return real_replace(a, b)

        with mock.patch("prep_music.os.replace", side_effect=fake_replace):
            prep_music.move_file(src, dst)

        self.assertFalse(os.path.exists(src))
        with open(dst, "rb") as f:
            self.assertEqual(f.read(), b"exdev-music-payload")


if __name__ == "__main__":
    unittest.main()
