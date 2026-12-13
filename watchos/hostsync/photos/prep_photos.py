#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""prep_photos.py — 把一個資料夾裡的照片轉成錶端可匯入的 JPEG，並產出 manifest.json。

只做 Mac 端轉換：縮放與轉檔全部交給 macOS 內建 /usr/bin/sips（含 HEIC 輸入），
Python 只用標準函式庫（不需 Pillow 等第三方套件）。

用法：
    prep_photos.py --in SRC_DIR --out OUT_DIR [--long-edge 480] [--quality 80] [--max-bytes 153600]

輸出：
    OUT_DIR/<uuid>.jpg   每張來源一個檔；檔名由來源內容雜湊決定（冪等）
    OUT_DIR/manifest.json
"""

from __future__ import annotations

import argparse
import errno
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import uuid
from datetime import datetime, timezone

SIPS = "/usr/bin/sips"
MDLS = "/usr/bin/mdls"

MIN_QUALITY = 40          # 品質重試的下限
QUALITY_STEP = 10         # 每重試一次降多少品質
MAX_QUALITY = 100

TAG_ORIENTATION = 0x0112
TAG_EXIF_IFD = 0x8769
TAG_DATETIME_ORIGINAL = 0x9003

# EXIF Orientation -> (sips -f 鏡射, sips -r 順時針角度)
# Orientation 的值描述「儲存的像素要怎麼轉，才是顯示時正確」：
#   1=原樣 2=左右鏡射 3=180度 4=上下鏡射 5=沿主對角線轉置
#   6=順時針90度 7=沿副對角線轉置 8=逆時針90度(=順時針270度)
# 轉置(5)與副轉置(7)要鏡射 + 旋轉合成，sips 沒有單一指令，所以拆成兩步：
# 先 -f（鏡射），再 -r（旋轉）。
ORIENTATION_TRANSFORMS = {
    1: (None, 0),
    2: ("horizontal", 0),
    3: (None, 180),
    4: ("vertical", 0),
    5: ("vertical", 90),
    6: (None, 90),
    7: ("horizontal", 90),
    8: (None, 270),
}

# 以檔頭判斷是否為圖片（不開影像解碼器、也不用第三方套件）
IMAGE_MAGIC = (
    (b"\xff\xd8\xff", "jpeg"),
    (b"\x89PNG\r\n\x1a\n", "png"),
    (b"II*\x00", "tiff"),
    (b"MM\x00*", "tiff"),
    (b"GIF87a", "gif"),
    (b"GIF89a", "gif"),
    (b"BM", "bmp"),
    (b"RIFF", "webp"),
)
HEIC_BRANDS = (b"heic", b"heix", b"hevc", b"hevx", b"mif1", b"msf1", b"avif")


class Skip(Exception):
    """這張來源要被略過（附原因）。"""


# ---------------------------------------------------------------- 基本工具

def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def uuid_from_sha256(digest):
    """sha256 前 16 bytes 轉成 RFC 4122 v5 版式的 UUID 字串。

    演算法（README 有完整說明）：
      1. b = sha256(來源檔內容).digest()[:16]
      2. b[6] = (b[6] & 0x0F) | 0x50   -> version 5
      3. b[8] = (b[8] & 0x3F) | 0x80   -> variant RFC 4122
      4. 輸出標準 8-4-4-4-12 十六進位字串
    同一份來源內容永遠得到同一個 UUID（不依賴路徑或時間）。
    """
    b = bytearray(digest[:16])
    b[6] = (b[6] & 0x0F) | 0x50
    b[8] = (b[8] & 0x3F) | 0x80
    return str(uuid.UUID(bytes=bytes(b)))


def sniff_image_format(path):
    """回傳影像格式名稱；不是圖片回傳 None。"""
    try:
        with open(path, "rb") as fh:
            head = fh.read(16)
    except OSError:
        return None
    for magic, name in IMAGE_MAGIC:
        if head.startswith(magic):
            return name
    if len(head) >= 12 and head[4:8] == b"ftyp" and head[8:12] in HEIC_BRANDS:
        return "heif"
    return None


def run_sips(args):
    """執行 sips，回傳 (ok, stdout, stderr)。"""
    try:
        proc = subprocess.run([SIPS] + args, capture_output=True, text=True)
    except OSError as exc:
        return False, "", str(exc)
    stdout = proc.stdout or ""
    stderr = proc.stderr or ""
    ok = proc.returncode == 0 and "Error" not in stderr
    return ok, stdout, stderr


_PROP_RE = re.compile(r"^\s*([A-Za-z0-9_]+)\s*:\s*(.*)$")


def sips_props(path, keys):
    """讀取 sips 的 -g 屬性，回傳 {key: value}。"""
    args = []
    for key in keys:
        args += ["-g", key]
    args.append(path)
    ok, out, err = run_sips(args)
    props = {}
    for line in out.splitlines():
        m = _PROP_RE.match(line)
        if m:
            props[m.group(1)] = m.group(2).strip()
    if not props:
        raise Skip("sips 讀取失敗：%s" % (err.strip() or "unknown error"))
    return props


def sips_dimensions(path):
    props = sips_props(path, ["pixelWidth", "pixelHeight"])
    try:
        return int(props["pixelWidth"]), int(props["pixelHeight"])
    except (KeyError, ValueError):
        raise Skip("sips 無法回報尺寸")


# ---------------------------------------------------------------- EXIF 解析

def _iter_jpeg_segments(data):
    i = 2
    n = len(data)
    while i + 4 <= n:
        if data[i] != 0xFF:
            return
        marker = data[i + 1]
        if marker in (0xD8, 0xD9, 0x01) or 0xD0 <= marker <= 0xD7:
            i += 2
            continue
        length = struct.unpack(">H", data[i + 2:i + 4])[0]
        yield marker, data[i + 4:i + 2 + length]
        if marker == 0xDA:      # SOS，後面是掃描資料
            return
        i += 2 + length


def _parse_tiff(tiff):
    """解析 TIFF/EXIF 區塊，回傳 {tag: value}（value 可能是 int 或 str）。"""
    if len(tiff) < 8:
        return {}
    if tiff[:2] == b"II":
        end = "<"
    elif tiff[:2] == b"MM":
        end = ">"
    else:
        return {}
    (ifd_offset,) = struct.unpack(end + "I", tiff[4:8])
    values = {}

    def read_ifd(offset):
        if offset + 2 > len(tiff):
            return
        (count,) = struct.unpack(end + "H", tiff[offset:offset + 2])
        for k in range(count):
            entry = offset + 2 + k * 12
            if entry + 12 > len(tiff):
                return
            tag, typ, cnt = struct.unpack(end + "HHI", tiff[entry:entry + 8])
            raw = tiff[entry + 8:entry + 12]
            if typ == 3:          # SHORT
                (v,) = struct.unpack(end + "H", raw[:2])
                values[tag] = v
            elif typ == 4:        # LONG
                (v,) = struct.unpack(end + "I", raw)
                values[tag] = v
            elif typ == 2:        # ASCII
                if cnt > 4:
                    (off,) = struct.unpack(end + "I", raw)
                    if off + cnt <= len(tiff):
                        values[tag] = tiff[off:off + cnt].rstrip(b"\x00").decode("ascii", "replace")
                    else:
                        values[tag] = ""
                else:
                    values[tag] = raw[:cnt].rstrip(b"\x00").decode("ascii", "replace")
            if tag == TAG_EXIF_IFD and typ == 4:
                (sub,) = struct.unpack(end + "I", raw)
                read_ifd(sub)

    read_ifd(ifd_offset)
    return values


def read_exif(path):
    """從 JPEG（APP1/Exif）或 PNG（eXIf）讀 EXIF，回傳 {tag: value}。"""
    try:
        with open(path, "rb") as fh:
            data = fh.read()
    except OSError:
        return {}
    tags = {}
    if data[:2] == b"\xff\xd8":
        for marker, payload in _iter_jpeg_segments(data):
            if marker == 0xE1 and payload[:6] == b"Exif\x00\x00":
                tags.update(_parse_tiff(payload[6:]))
    elif data[:8] == b"\x89PNG\r\n\x1a\n":
        offset = 8
        while offset + 8 <= len(data):
            (length,) = struct.unpack(">I", data[offset:offset + 4])
            ctype = data[offset + 4:offset + 8]
            body = data[offset + 8:offset + 8 + length]
            if ctype == b"eXIf":
                tags.update(_parse_tiff(body))
                break
            if ctype == b"IEND":
                break
            offset += 12 + length
    return tags


def set_orientation(path, value):
    """把 JPEG 的 EXIF Orientation 標成 value（原地等長位元組修改）。

    sips 的 --deleteTag 在本機實測不可用（Error 13: an unknown error occurred），
    所以自己改寫標籤值。
    回傳是否真的有改到。
    """
    with open(path, "rb") as fh:
        data = bytearray(fh.read())
    changed = False
    i = 2
    n = len(data)
    while i + 4 <= n:
        if data[i] != 0xFF:
            break
        marker = data[i + 1]
        if marker in (0xD8, 0xD9, 0x01) or 0xD0 <= marker <= 0xD7:
            i += 2
            continue
        length = struct.unpack(">H", data[i + 2:i + 4])[0]
        payload_start = i + 4
        if marker == 0xE1 and data[payload_start:payload_start + 6] == b"Exif\x00\x00":
            tiff_start = payload_start + 6
            tiff = bytes(data[tiff_start:tiff_start + length - 8])
            if len(tiff) >= 8:
                end = "<" if tiff[:2] == b"II" else ">"
                (ifd_offset,) = struct.unpack(end + "I", tiff[4:8])
                (count,) = struct.unpack(end + "H", tiff[ifd_offset:ifd_offset + 2])
                for k in range(count):
                    entry = tiff_start + ifd_offset + 2 + k * 12
                    if entry + 12 > len(data):
                        break
                    (tag,) = struct.unpack(end + "H", data[entry:entry + 2])
                    if tag != TAG_ORIENTATION:
                        continue
                    typ = struct.unpack(end + "H", data[entry + 2:entry + 4])[0]
                    if typ == 3:      # SHORT，值放在欄位前 2 bytes
                        data[entry + 8:entry + 12] = struct.pack(end + "H", value) + b"\x00\x00"
                    else:            # LONG
                        data[entry + 8:entry + 12] = struct.pack(end + "I", value)
                    changed = True
                    break
            break
        if marker == 0xDA:
            break
        i += 2 + length
    if changed:
        with open(path, "wb") as fh:
            fh.write(bytes(data))
    return changed


def normalize_exif_datetime(raw):
    """'2020:03:04 12:34:56' -> '2020-03-04T12:34:56'（讀不到回 None）。"""
    if not raw:
        return None
    for fmt in ("%Y:%m:%d %H:%M:%S", "%Y-%m-%d %H:%M:%S"):
        try:
            return datetime.strptime(raw.strip(), fmt).isoformat()
        except ValueError:
            continue
    return None


def mdls_creation_date(path):
    """mdls kMDItemContentCreationDate -> (ISO 字串或 None, 原始字串或 None)。

    實測：Spotlight 對相機照片常回報 EXIF DateTimeOriginal，但對一般檔案只回報
    檔案時間，所以只能當備援。
    """
    try:
        proc = subprocess.run(
            [MDLS, "-raw", "-name", "kMDItemContentCreationDate", path],
            capture_output=True, text=True,
        )
    except OSError:
        return None, None
    raw = (proc.stdout or "").strip()
    if not raw or raw == "(null)":
        return None, None
    iso = None
    for fmt in ("%Y-%m-%d %H:%M:%S %z", "%Y-%m-%d %H:%M:%S"):
        try:
            iso = datetime.strptime(raw, fmt).isoformat()
            break
        except ValueError:
            continue
    return iso, raw


# ---------------------------------------------------------------- 轉檔流程

def quality_sequence(start_quality):
    """品質重試序列：start, start-10, ... 最低 MIN_QUALITY。"""
    q = min(max(start_quality, MIN_QUALITY), MAX_QUALITY)
    seq = []
    while True:
        seq.append(q)
        if q <= MIN_QUALITY:
            break
        q = max(MIN_QUALITY, q - QUALITY_STEP)
    return seq


def convert_with_sips(src, stage, out_path, quality, long_edge, rotate, src_long_edge):
    """用 sips 轉出 JPEG。

    步驟（順序有意義）：
      1. 需要鏡射時，先用 sips -f 做鏡射（保留來源格式，不做多一次 JPEG 重編碼）
      2. 轉 JPEG + 設定品質 + 旋轉 + 縮放
    縮放只在來源長邊 > long_edge 時做，避免 sips -Z 把小圖放大。
    """
    args = ["-s", "format", "jpeg", "-s", "formatOptions", str(quality)]
    source = src
    if stage is not None:
        flip, stage_path = stage
        ok, _, err = run_sips(["-f", flip, src, "--out", stage_path])
        if not ok or not os.path.exists(stage_path):
            raise Skip("sips 鏡射失敗：%s" % (err.strip() or "unknown error"))
        source = stage_path
    if rotate:
        args += ["-r", str(rotate)]
    if long_edge and src_long_edge > long_edge:
        args += ["-Z", str(long_edge)]
    ok, _, err = run_sips(args + [source, "--out", out_path])
    if not ok or not os.path.exists(out_path):
        raise Skip("sips 轉檔失敗：%s" % (err.strip() or "unknown error"))
    return out_path


def move_file(src, dst):
    """搬移檔案，跨裝置（EXDEV）時改用同目錄暫存檔原子替換。"""
    try:
        os.replace(src, dst)
    except OSError as exc:
        if exc.errno != errno.EXDEV:
            raise
        tmp_dst = "%s.tmp.%d" % (dst, os.getpid())
        try:
            shutil.copyfile(src, tmp_dst)
            os.replace(tmp_dst, dst)
        finally:
            if os.path.exists(tmp_dst):
                os.remove(tmp_dst)
        if os.path.exists(src):
            os.remove(src)


def process_file(src, out_dir, args, tmpdir):
    """處理單一來源檔，回傳 manifest item。"""
    rel = os.path.relpath(src, args.in_dir).replace(os.sep, "/")
    fmt = sniff_image_format(src)
    if fmt is None:
        raise Skip("不是圖片（檔頭判斷）")

    exif = read_exif(src)
    orientation = exif.get(TAG_ORIENTATION, 1)
    warnings = []
    if orientation not in ORIENTATION_TRANSFORMS:
        warnings.append("未知 EXIF orientation %s，已視為 1" % orientation)
        orientation = 1
    flip, rotate = ORIENTATION_TRANSFORMS[orientation]

    src_width, src_height = sips_dimensions(src)
    src_long_edge = max(src_width, src_height)

    digest = sha256_file(src)
    out_name = uuid_from_sha256(bytes.fromhex(digest)) + ".jpg"
    out_path = os.path.join(out_dir, out_name)

    stage = None
    if flip:
        ext = os.path.splitext(src)[1] or ".jpg"
        stage = (flip, os.path.join(tmpdir, "stage_flip" + ext))

    final_quality = None
    last_bytes = None
    tmp_out = os.path.join(tmpdir, "conv.jpg")
    attempts = []
    for quality in quality_sequence(args.quality):
        if os.path.exists(tmp_out):
            os.remove(tmp_out)
        convert_with_sips(src, stage, tmp_out, quality, args.long_edge, rotate, src_long_edge)
        size = os.path.getsize(tmp_out)
        attempts.append({"quality": quality, "bytes": size})
        final_quality = quality
        last_bytes = size
        if size <= args.max_bytes:
            break
    if last_bytes is None or last_bytes > args.max_bytes:
        raise Skip("品質降到 %d 仍超過 --max-bytes（%d bytes）"
                   % (final_quality or MIN_QUALITY, last_bytes or 0))

    # 物理像素已套用方向，EXIF Orientation 必須設回 1，否則顯示端會再轉一次
    if orientation != 1:
        if not set_orientation(tmp_out, 1):
            warnings.append("輸出 JPEG 找不到 EXIF Orientation 標籤，無法重設為 1")

    out_width, out_height = sips_dimensions(tmp_out)
    out_sha = sha256_file(tmp_out)

    unchanged = False
    if os.path.exists(out_path) and sha256_file(out_path) == out_sha:
        unchanged = True
    else:
        move_file(tmp_out, out_path)

    captured_at = None
    captured_source = None
    exif_dt = normalize_exif_datetime(exif.get(TAG_DATETIME_ORIGINAL, ""))
    if exif_dt:
        captured_at = exif_dt
        captured_source = "exif"
    else:
        iso, _raw = mdls_creation_date(src)
        if iso:
            captured_at = iso
            captured_source = "mdls"

    transform_desc = []
    if flip:
        transform_desc.append("flip-%s" % flip)
    if rotate:
        transform_desc.append("rotate-%dcw" % rotate)

    return {
        "source": rel,
        "source_format": fmt,
        "output": out_name,
        "width": out_width,
        "height": out_height,
        "bytes": last_bytes,
        "quality": final_quality,
        "sha256": out_sha,
        "captured_at": captured_at,
        "captured_at_source": captured_source,
        "exif_orientation": orientation,
        "transform": transform_desc,
        "source_width": src_width,
        "source_height": src_height,
        "attempts": attempts,
        "unchanged": unchanged,
        "warnings": warnings,
    }


def collect_files(src_root, out_dir):
    """列出來源資料夾裡的所有檔案（遞迴、排序）。"""
    out_abs = os.path.abspath(out_dir)
    files = []
    for root, dirs, names in os.walk(src_root):
        # 若輸出目錄在來源目錄裡，不要把輸出再當成來源
        dirs[:] = sorted(d for d in dirs if os.path.abspath(os.path.join(root, d)) != out_abs)
        for name in sorted(names):
            path = os.path.join(root, name)
            if os.path.isfile(path) and not os.path.islink(path):
                files.append(path)
    return files


def main(argv=None):
    parser = argparse.ArgumentParser(
        prog="prep_photos.py",
        description="把資料夾裡的照片轉成錶端可匯入的 JPEG（長邊 <= --long-edge）並產出 manifest.json。",
    )
    parser.add_argument("--in", dest="in_dir", required=True, help="來源資料夾")
    parser.add_argument("--out", dest="out_dir", required=True, help="輸出資料夾")
    parser.add_argument("--long-edge", type=int, default=480, help="輸出長邊上限 px（預設 480）")
    parser.add_argument("--quality", type=int, default=80, help="起始 JPEG 品質（預設 80）")
    parser.add_argument("--max-bytes", type=int, default=153600, help="單檔大小上限 bytes（預設 153600）")
    args = parser.parse_args(argv)

    if not os.path.isdir(args.in_dir):
        parser.error("--in 必須是存在的資料夾：%s" % args.in_dir)
    if args.long_edge < 1:
        parser.error("--long-edge 必須 >= 1")
    if args.max_bytes < 1:
        parser.error("--max-bytes 必須 >= 1")
    if not os.path.exists(SIPS):
        parser.error("找不到 %s，此工具只能在 macOS 上執行" % SIPS)

    os.makedirs(args.out_dir, exist_ok=True)
    files = collect_files(args.in_dir, args.out_dir)

    items = []
    skipped = []
    tmpdir = tempfile.mkdtemp(prefix="prep_photos_")
    try:
        for path in files:
            try:
                items.append(process_file(path, args.out_dir, args, tmpdir))
            except Skip as exc:
                rel = os.path.relpath(path, args.in_dir).replace(os.sep, "/")
                skipped.append({"source": rel, "reason": str(exc)})
            except Exception as exc:      # noqa: BLE001 - 單張失敗不該中止整批
                rel = os.path.relpath(path, args.in_dir).replace(os.sep, "/")
                skipped.append({"source": rel,
                                "reason": "未預期錯誤：%s: %s" % (type(exc).__name__, exc)})
    finally:
        for name in os.listdir(tmpdir):
            try:
                os.remove(os.path.join(tmpdir, name))
            except OSError:
                pass
        try:
            os.rmdir(tmpdir)
        except OSError:
            pass

    manifest = {
        "schema_version": 1,
        "generated_at": datetime.now(timezone.utc).astimezone().isoformat(timespec="seconds"),
        "source_dir": os.path.abspath(args.in_dir),
        "output_dir": os.path.abspath(args.out_dir),
        "settings": {
            "long_edge": args.long_edge,
            "quality": min(max(args.quality, MIN_QUALITY), MAX_QUALITY),
            "max_bytes": args.max_bytes,
            "min_quality": MIN_QUALITY,
            "quality_step": QUALITY_STEP,
        },
        "items": items,
        "skipped": skipped,
    }
    manifest_path = os.path.join(args.out_dir, "manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as fh:
        json.dump(manifest, fh, ensure_ascii=False, indent=2)
        fh.write("\n")

    print("來源檔案：%d" % len(files))
    print("成功轉換：%d" % len(items))
    print("略過：%d" % len(skipped))
    for entry in skipped:
        print("  - 略過 %s：%s" % (entry["source"], entry["reason"]))
    print("manifest：%s" % manifest_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
