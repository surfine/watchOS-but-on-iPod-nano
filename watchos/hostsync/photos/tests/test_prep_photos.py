#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""prep_photos.py 的單元測試（全用合成資料，不碰真實照片）。"""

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
TOOL = os.path.join(ROOT, "prep_photos.py")
sys.path.insert(0, ROOT)
sys.path.insert(0, HERE)

import prep_photos  # noqa: E402
import fixtures     # noqa: E402


class PureHelperTests(unittest.TestCase):
    def test_uuid_from_sha256_is_deterministic_v5_layout(self):
        digest = hashlib.sha256(b"synthetic-photo-bytes").digest()
        u1 = prep_photos.uuid_from_sha256(digest)
        u2 = prep_photos.uuid_from_sha256(digest)
        self.assertEqual(u1, u2)
        self.assertRegex(u1, r"^[0-9a-f]{8}-[0-9a-f]{4}-5[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$")

    def test_sniff_image_format_magic_bytes(self):
        with tempfile.TemporaryDirectory() as tmp:
            cases = {
                "a.jpg": (b"\xff\xd8\xff\xe0rest", "jpeg"),
                "b.png": (b"\x89PNG\r\n\x1a\nrest", "png"),
                "c.tif": (b"II*\x00rest", "tiff"),
                "d.gif": (b"GIF89arest", "gif"),
                "e.bmp": (b"BMrest", "bmp"),
                "f.webp": (b"RIFF1234WEBP", "webp"),
                "g.heic": (b"\x00\x00\x00\x18ftypheic\x00\x00", "heif"),
                "h.txt": (b"plain text", None),
            }
            for name, (payload, expected) in cases.items():
                p = os.path.join(tmp, name)
                with open(p, "wb") as f:
                    f.write(payload)
                self.assertEqual(prep_photos.sniff_image_format(p), expected, name)

    def test_quality_sequence_bounds(self):
        self.assertEqual(prep_photos.quality_sequence(80), [80, 70, 60, 50, 40])
        self.assertEqual(prep_photos.quality_sequence(120), [100, 90, 80, 70, 60, 50, 40])
        self.assertEqual(prep_photos.quality_sequence(20), [40])


class SameOutDirAndOverwriteTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="test_prep_photos_")
        self.src = os.path.join(self.tmp, "src")
        self.out = os.path.join(self.tmp, "out")
        os.makedirs(self.src)
        png = os.path.join(self.src, "grad.png")
        fixtures.write_png(png, 800, 600, fixtures.gradient)

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def _run(self, *extra):
        return subprocess.run(
            [sys.executable, TOOL, "--in", self.src, "--out", self.out, *extra],
            capture_output=True, text=True, check=False,
        )

    def _manifest(self):
        with open(os.path.join(self.out, "manifest.json"), encoding="utf-8") as f:
            return json.load(f)

    def test_same_out_dir_rerun_is_idempotent(self):
        r1 = self._run()
        self.assertEqual(r1.returncode, 0, r1.stderr)
        m1 = self._manifest()
        self.assertEqual(len(m1["items"]), 1)
        self.assertFalse(m1["items"][0]["unchanged"])

        r2 = self._run()
        self.assertEqual(r2.returncode, 0, r2.stderr)
        m2 = self._manifest()
        self.assertEqual(len(m2["items"]), 1)
        self.assertTrue(m2["items"][0]["unchanged"])
        self.assertEqual(m1["items"][0]["sha256"], m2["items"][0]["sha256"])

    def test_same_out_dir_different_long_edge_updates_file(self):
        r1 = self._run("--long-edge", "480")
        self.assertEqual(r1.returncode, 0, r1.stderr)
        m1 = self._manifest()
        out_file = os.path.join(self.out, m1["items"][0]["output"])
        sha1 = m1["items"][0]["sha256"]

        r2 = self._run("--long-edge", "240")
        self.assertEqual(r2.returncode, 0, r2.stderr)
        m2 = self._manifest()
        item2 = m2["items"][0]
        self.assertFalse(item2["unchanged"])
        self.assertEqual(item2["width"], 240)
        self.assertNotEqual(item2["sha256"], sha1)
        self.assertEqual(prep_photos.sha256_file(out_file), item2["sha256"])
        self.assertEqual(os.path.getsize(out_file), item2["bytes"])

    def test_move_file_handles_exdev(self):
        src = os.path.join(self.tmp, "src_exdev.bin")
        dst = os.path.join(self.tmp, "dst_exdev.bin")
        with open(src, "wb") as f:
            f.write(b"exdev-payload")

        real_replace = os.replace
        calls = {"n": 0}

        def fake_replace(a, b):
            calls["n"] += 1
            if calls["n"] == 1:
                raise OSError(errno.EXDEV, "Cross-device link")
            return real_replace(a, b)

        with mock.patch("prep_photos.os.replace", side_effect=fake_replace):
            prep_photos.move_file(src, dst)

        self.assertFalse(os.path.exists(src))
        with open(dst, "rb") as f:
            self.assertEqual(f.read(), b"exdev-payload")


if __name__ == "__main__":
    unittest.main()
