#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""fixtures.py — 用 ffmpeg 的 sine 合成測試曲與測試封面。

全部自行產生，不使用使用者的音樂。只用標準函式庫 + 本機 ffmpeg。

用法：fixtures.py SRC_DIR
"""

import os
import subprocess
import sys

FFMPEG = "/opt/homebrew/bin/ffmpeg"


def ffmpeg(args):
    proc = subprocess.run([FFMPEG] + args, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError("ffmpeg 失敗：%s\n%s" % (" ".join(args), proc.stderr.strip()))
    return proc.stdout


def make_cover(path, size, color):
    """用 lavfi 的 color 來源合成一張 PNG 封面。"""
    ffmpeg(["-v", "error", "-y", "-f", "lavfi",
            "-i", "color=c=%s:s=%s:d=1" % (color, size),
            "-frames:v", "1", path])
    return path


def make_track(path, codec_args, metadata=None, cover=None,
               frequency=440, duration=2, sample_rate=44100, channels=1):
    """用 sine 合成一首測試曲，可寫入標籤並嵌入封面。"""
    cmd = ["-v", "error", "-y", "-f", "lavfi",
           "-i", "sine=frequency=%d:duration=%d:sample_rate=%d"
                 % (frequency, duration, sample_rate)]
    if cover:
        cmd += ["-i", cover]
    cmd += ["-map", "0:a"]
    if cover:
        cmd += ["-map", "1:v", "-c:v", "png", "-disposition:v", "attached_pic"]
    cmd += list(codec_args)
    if channels and channels != 1:
        cmd += ["-ac", str(channels)]
    for key, value in (metadata or {}).items():
        cmd += ["-metadata", "%s=%s" % (key, value)]
    cmd.append(path)
    ffmpeg(cmd)
    return path


def build(src_dir):
    os.makedirs(src_dir, exist_ok=True)
    cover_big = make_cover(os.path.join(src_dir, "_cover_big.png"), "400x300", "red")
    cover_small = make_cover(os.path.join(src_dir, "_cover_small.png"), "100x80", "blue")

    album_a = os.path.join(src_dir, "albumA")
    album_b = os.path.join(src_dir, "albumB")
    misc = os.path.join(src_dir, "misc")
    sub = os.path.join(src_dir, "sub")
    for d in (album_a, album_b, misc, sub):
        os.makedirs(d, exist_ok=True)

    full_tags = {
        "title": "Alpha One",
        "artist": "Artist A",
        "album": "Album A",
        "album_artist": "Album Artist A",
        "track": "1/10",
        "disc": "1/2",
        "date": "2019",
        "genre": "Pop",
    }
    # 1. MP3 + 完整標籤 + 封面（應原樣複製）
    make_track(os.path.join(album_a, "01.mp3"),
               ["-c:a", "libmp3lame", "-b:a", "128k"],
               metadata=full_tags, cover=cover_big, frequency=440)

    # 2. 同一張封面的第二首（應只存一份封面）
    tags2 = dict(full_tags)
    tags2["title"] = "Alpha Two"
    tags2["track"] = "2/10"
    make_track(os.path.join(album_a, "02.mp3"),
               ["-c:a", "libmp3lame", "-b:a", "128k"],
               metadata=tags2, cover=cover_big, frequency=494)

    # 3. 完全沒有標籤的 FLAC（缺標籤應為 null，不得從檔名猜）
    make_track(os.path.join(album_b, "01.flac"), ["-c:a", "flac"], frequency=523)

    # 4. WAV（有部分標籤，應轉 AAC-LC）
    make_track(os.path.join(album_b, "02.wav"), ["-c:a", "pcm_s16le"],
               metadata={"title": "Beta Two", "album": "Album B", "track": "2"},
               frequency=587)

    # 5. AAC-LC 的 .m4a（應原樣複製）
    make_track(os.path.join(misc, "lc.m4a"),
               ["-c:a", "aac", "-profile:a", "aac_low", "-b:a", "128k"],
               metadata={"title": "Gamma"}, frequency=659)

    # 6. 96 kHz 的 FLAC（應轉 44.1 kHz）
    make_track(os.path.join(misc, "hi.flac"), ["-c:a", "flac"],
               metadata={"title": "Delta"}, frequency=698, sample_rate=96000)

    # 7. 6 聲道的 FLAC（應降到最多 2 聲道）
    make_track(os.path.join(misc, "six.flac"), ["-c:a", "flac"],
               metadata={"title": "Epsilon"}, frequency=784, channels=6)

    # 8. ALAC 的 .m4a（非 AAC-LC，應轉 AAC-LC）
    make_track(os.path.join(misc, "alac.m4a"), ["-c:a", "alac"],
               metadata={"title": "Zeta"}, frequency=880)

    # 9. 小封面（小於 240 px，不應被放大）
    make_track(os.path.join(misc, "cover_small.mp3"),
               ["-c:a", "libmp3lame", "-b:a", "128k"],
               metadata={"title": "Eta"}, cover=cover_small, frequency=988)

    # 非音訊檔（應被略過並記錄原因）
    with open(os.path.join(src_dir, "notes.txt"), "w", encoding="utf-8") as fh:
        fh.write("這不是音樂，應該被略過。\n")
    with open(os.path.join(sub, "readme.md"), "w", encoding="utf-8") as fh:
        fh.write("# 也不是音樂\n")
    # 副檔名像音訊、但 ffprobe 讀不了的檔案
    with open(os.path.join(misc, "junk.m4a"), "wb") as fh:
        fh.write(os.urandom(3000))

    for cover in (cover_big, cover_small):
        os.remove(cover)

    print("fixtures 已產生於 %s" % src_dir)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("用法：fixtures.py SRC_DIR")
        sys.exit(2)
    build(sys.argv[1])
