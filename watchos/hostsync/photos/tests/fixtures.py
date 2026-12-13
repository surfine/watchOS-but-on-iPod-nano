#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""fixtures.py — 產生測試圖（純色、漸層、大尺寸、直式、EXIF 方向、HEIC…）。

全部自行產生，不使用使用者照片。只用標準函式庫 + macOS 內建 sips。
"""

import os
import struct
import subprocess
import sys
import zlib

SIPS = "/usr/bin/sips"


# ---------------------------------------------------------------- PNG 產生

def _chunk(ctype, data):
    payload = ctype + data
    return struct.pack(">I", len(data)) + payload + struct.pack(">I", zlib.crc32(payload) & 0xFFFFFFFF)


def write_png(path, width, height, pixel_fn):
    """寫 PNG；pixel_fn(x, y) -> (r, g, b)。"""
    raw = bytearray()
    for y in range(height):
        raw.append(0)                       # filter type 0
        for x in range(width):
            r, g, b = pixel_fn(x, y)
            raw += bytes((r & 255, g & 255, b & 255))
    blob = b"\x89PNG\r\n\x1a\n"
    blob += _chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    blob += _chunk(b"IDAT", zlib.compress(bytes(raw), 6))
    blob += _chunk(b"IEND", b"")
    with open(path, "wb") as fh:
        fh.write(blob)


def solid(r, g, b):
    return lambda x, y: (r, g, b)


def gradient(x, y):
    return (x % 256, y % 256, (x + y) % 256)


def noisy(x, y):
    """廉價雜訊，讓 JPEG 壓縮率變差（用來測品質重試與跳過）。"""
    v = (x * 7919 + y * 104729) & 0xFFFFFF
    return ((v >> 16) & 255, (v >> 8) & 255, v & 255)


# ---------------------------------------------------------------- sips

def sips(args):
    proc = subprocess.run([SIPS] + args, capture_output=True, text=True)
    if proc.returncode != 0 or "Error" in (proc.stderr or ""):
        raise RuntimeError("sips %s 失敗：%s" % (" ".join(args), proc.stderr.strip()))
    return proc.stdout


# ---------------------------------------------------------------- EXIF 注入

def build_exif_app1(orientation=None, datetime_original=None):
    """產生一個 APP1/Exif 區段（含 Orientation 與 DateTimeOriginal）。"""
    tiff = bytearray(b"II" + struct.pack("<HI", 42, 8))
    n0 = (1 if orientation is not None else 0) + (1 if datetime_original else 0)
    off_ifd0 = 8
    off_exififd = off_ifd0 + 2 + n0 * 12 + 4
    n1 = 1 if datetime_original else 0
    off_str = off_exififd + 2 + n1 * 12 + 4

    tiff += struct.pack("<H", n0)
    if orientation is not None:
        tiff += struct.pack("<HHI", 0x0112, 3, 1) + struct.pack("<HH", orientation, 0)
    if datetime_original:
        tiff += struct.pack("<HHI", 0x8769, 4, 1) + struct.pack("<I", off_exififd)
    tiff += struct.pack("<I", 0)

    tiff += struct.pack("<H", n1)
    if datetime_original:
        s = datetime_original.encode("ascii") + b"\x00"
        tiff += struct.pack("<HHI", 0x9003, 2, len(s)) + struct.pack("<I", off_str)
        tiff += struct.pack("<I", 0)
        tiff += s

    payload = b"Exif\x00\x00" + bytes(tiff)
    return b"\xff\xe1" + struct.pack(">H", len(payload) + 2) + payload


def strip_app1(jpeg_bytes):
    """移除所有 APP1（Exif）區段，只留影像本體。"""
    out = bytearray(jpeg_bytes[:2])
    i = 2
    n = len(jpeg_bytes)
    while i + 4 <= n:
        if jpeg_bytes[i] != 0xFF:
            break
        marker = jpeg_bytes[i + 1]
        if marker in (0xD8, 0xD9, 0x01) or 0xD0 <= marker <= 0xD7:
            out += jpeg_bytes[i:i + 2]
            i += 2
            continue
        length = struct.unpack(">H", jpeg_bytes[i + 2:i + 4])[0]
        if marker != 0xE1:
            out += jpeg_bytes[i:i + 2 + length]
        i += 2 + length
    return bytes(out)


def make_jpeg_with_exif(png_path, out_path, orientation=None, datetime_original=None):
    """做一張只有單一 EXIF 區段的 JPEG（orientation / DateTimeOriginal）。"""
    tmp = out_path + ".tmp.jpg"
    sips(["-s", "format", "jpeg", "-s", "formatOptions", "90", png_path, "--out", tmp])
    with open(tmp, "rb") as fh:
        plain = strip_app1(fh.read())
    app1 = build_exif_app1(orientation, datetime_original)
    with open(out_path, "wb") as fh:
        fh.write(plain[:2] + app1 + plain[2:])
    os.remove(tmp)
    return out_path


# ---------------------------------------------------------------- BMP 讀取

def read_bmp(path):
    """回傳 (width, height, rows)；rows[y][x] = (r, g, b)。"""
    with open(path, "rb") as fh:
        d = fh.read()
    offset = struct.unpack("<I", d[10:14])[0]
    width = struct.unpack("<i", d[18:22])[0]
    height = struct.unpack("<i", d[22:26])[0]
    bpp = struct.unpack("<H", d[28:30])[0]
    row_bytes = ((width * bpp // 8) + 3) // 4 * 4
    rows = []
    for y in range(abs(height)):
        base = offset + y * row_bytes
        row = []
        for x in range(width):
            p = base + x * (bpp // 8)
            b, g, r = d[p:p + 3]
            row.append((r, g, b))
        rows.append(row)
    if height > 0:
        rows.reverse()
    return width, abs(height), rows


def sips_to_bmp(src, dst, extra=None):
    args = ["-s", "format", "bmp"]
    if extra:
        args += extra
    args += [src, "--out", dst]
    sips(args)
    return dst


# ---------------------------------------------------------------- 主流程

def build(src_dir):
    os.makedirs(src_dir, exist_ok=True)
    os.makedirs(os.path.join(src_dir, "sub"), exist_ok=True)

    # 純色
    write_png(os.path.join(src_dir, "solid.png"), 600, 400, solid(200, 60, 40))
    # 漸層（大尺寸 4000x3000）
    write_png(os.path.join(src_dir, "gradient.png"), 4000, 3000, gradient)
    # 直式 900x1600
    write_png(os.path.join(src_dir, "portrait.png"), 900, 1600, gradient)
    # 小圖（測試不放大）
    write_png(os.path.join(src_dir, "small.png"), 120, 90, solid(10, 120, 200))
    # 雜訊圖（測試品質重試）
    write_png(os.path.join(src_dir, "noisy.png"), 1000, 750, noisy)
    # 子目錄
    write_png(os.path.join(src_dir, "sub", "nested.png"), 320, 240, gradient)

    # JPEG
    sips(["-s", "format", "jpeg", "-s", "formatOptions", "90",
          os.path.join(src_dir, "gradient.png"), "--out", os.path.join(src_dir, "photo.jpg")])
    # HEIC（sips 可寫 heic）
    sips(["-s", "format", "heic", os.path.join(src_dir, "photo.jpg"),
          "--out", os.path.join(src_dir, "photo.heic")])

    # 帶 EXIF 方向的 JPEG：儲存尺寸是橫的 480x360，orientation=6 代表顯示時要順時針轉 90 度
    write_png(os.path.join(src_dir, "_orient_src.png"), 480, 360, gradient)
    make_jpeg_with_exif(os.path.join(src_dir, "_orient_src.png"),
                        os.path.join(src_dir, "oriented6.jpg"), orientation=6,
                        datetime_original="2020:03:04 12:34:56")
    make_jpeg_with_exif(os.path.join(src_dir, "_orient_src.png"),
                        os.path.join(src_dir, "oriented8.jpg"), orientation=8)
    make_jpeg_with_exif(os.path.join(src_dir, "_orient_src.png"),
                        os.path.join(src_dir, "oriented1.jpg"), orientation=1,
                        datetime_original="2021:07:08 09:10:11")
    os.remove(os.path.join(src_dir, "_orient_src.png"))

    # 不是圖片
    with open(os.path.join(src_dir, "notes.txt"), "w", encoding="utf-8") as fh:
        fh.write("這不是圖片，應該被略過。\n")
    with open(os.path.join(src_dir, "sub", "readme.md"), "w", encoding="utf-8") as fh:
        fh.write("# 也不是圖片\n")

    # 純雜訊來源（單獨一個資料夾，用於「品質降到 40 仍過大」的跳過測試）
    noise_dir = os.path.join(os.path.dirname(src_dir), "noise_only")
    os.makedirs(noise_dir, exist_ok=True)
    write_png(os.path.join(noise_dir, "noise.png"), 1000, 750, noisy)

    print("fixtures 已產生於 %s" % src_dir)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("用法：fixtures.py SRC_DIR")
        sys.exit(2)
    build(sys.argv[1])
