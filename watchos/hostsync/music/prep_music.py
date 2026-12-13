#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""prep_music.py — 把一個資料夾裡的音樂整理成錶端能播放的檔案與 manifest.json。

只做 Mac 端準備：轉檔與抽封面全部交給本機 ffmpeg / ffprobe（/opt/homebrew/bin），
Python 只用標準函式庫（不需要任何第三方套件）。

用法：
    prep_music.py --in SRC_DIR --out OUT_DIR [--aac-kbps 192] [--fixed-time]

輸出：
    OUT_DIR/<uuid><ext>      每個來源一個檔；檔名由來源內容雜湊決定（冪等）
    OUT_DIR/art/<sha>.jpg    內嵌封面，縮到長邊 240 px；同一張封面只存一份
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
import subprocess
import sys
import tempfile
import uuid
from datetime import datetime, timezone

FFMPEG = "/opt/homebrew/bin/ffmpeg"
FFPROBE = "/opt/homebrew/bin/ffprobe"

ART_LONG_EDGE = 240                 # 封面長邊上限（px）
ART_JPEG_Q = 3                      # ffmpeg -q:v（2-5 約等於視覺上無損）
KEEP_SAMPLE_RATES = (44100, 48000)  # 這兩個取樣率原樣保留
FALLBACK_SAMPLE_RATE = 44100        # 其餘一律轉 44.1 kHz
MAX_CHANNELS = 2                    # 最多 2 聲道
COPY_EXTENSIONS = (".mp3", ".m4a", ".aac")
TRANSCODE_EXTENSION = ".m4a"
FIXED_TIME = "1970-01-01T00:00:00+00:00"   # --fixed-time 用的固定時間

# 不同容器對同一個標籤可能用不同鍵名，這裡只做「鍵名對應」，不從檔名或內容猜值。
TAG_ALIASES = {
    "tracknumber": "track",
    "tracktotal": "tracktotal",
    "discnumber": "disc",
    "disctotal": "disctotal",
    "albumartist": "album_artist",
    "album artist": "album_artist",
    "band": "album_artist",
    "originaldate": "date",
    "year": "year",
}

# DRM 判斷只看這幾個地方（見 README「未解問題」：本機沒有 DRM 樣本可驗證）。
DRM_CODEC_NAMES = ("drms", "drmi", "drmx")
DRM_KEY_HINTS = ("drm", "encrypt", "protect")


class Skip(Exception):
    """這個來源要被略過（附原因）。"""


# ---------------------------------------------------------------- 基本工具

def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def uuid_from_sha256(digest):
    """sha256 前 16 bytes 轉成 RFC 4122 v5 版式的 UUID 字串。

    演算法與 prep_photos.py 相同：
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


def run(cmd):
    """執行外部指令，回傳 (ok, stdout, stderr)。"""
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True)
    except OSError as exc:
        return False, "", str(exc)
    return proc.returncode == 0, proc.stdout or "", proc.stderr or ""


_ADDR_RE = re.compile(r"0x[0-9a-fA-F]+")


def reason_text(text, limit=2):
    """把外部指令的訊息整理成可重現的原因字串。

    ffprobe / ffmpeg 的錯誤訊息會帶 @ 0x7f... 這種每次都不同的記憶體位址，
    同一個錯誤的訊息行順序也不固定；不處理會讓 manifest 每次重跑都不一樣
    （工單要求逐位元可重現）。這裡去掉位址、去重並排序，最多取 limit 行。
    """
    lines = [" ".join(line.split()) for line in (text or "").splitlines()]
    lines = sorted({_ADDR_RE.sub("0xXXXX", line) for line in lines if line})
    return "; ".join(lines[:limit])


# ---------------------------------------------------------------- ffprobe

def probe(path):
    """用 ffprobe 讀檔案資訊，回傳 (info, stderr)；讀不了就 raise Skip。"""
    ok, out, err = run([FFPROBE, "-v", "error", "-print_format", "json",
                        "-show_format", "-show_streams", path])
    if not ok:
        raise Skip("ffprobe 讀不了：%s" % (reason_text(err) or "unknown error"))
    try:
        data = json.loads(out)
    except ValueError as exc:
        raise Skip("ffprobe 輸出無法解析：%s" % exc)
    if not data.get("streams"):
        raise Skip("ffprobe 讀不到任何串流")
    return data, err


def audio_streams(info):
    return [s for s in info.get("streams", []) if s.get("codec_type") == "audio"]


def cover_streams(info):
    return [s for s in info.get("streams", [])
            if s.get("codec_type") == "video"
            and (s.get("disposition") or {}).get("attached_pic") == 1]


def merged_tags(info, audio):
    """合併 format 與音訊串流的標籤（鍵名轉小寫並做別名對應）；format 優先。"""
    tags = {}
    for source in (audio or {}, (info.get("format") or {})):
        for key, value in (source.get("tags") or {}).items():
            name = str(key).strip().lower()
            name = TAG_ALIASES.get(name, name)
            if value is None:
                continue
            text = str(value).strip()
            if text == "":
                continue
            tags.setdefault(name, text)
    return tags


def drm_reason(info, stderr_text=""):
    """回傳 DRM 的判斷依據；沒有跡象回傳 None。"""
    for stream in info.get("streams", []):
        codec = str(stream.get("codec_name") or "").lower()
        tag = str(stream.get("codec_tag_string") or "").lower()
        if codec in DRM_CODEC_NAMES or tag in DRM_CODEC_NAMES:
            return "codec=%s" % (codec or tag)
    for holder in [info.get("format") or {}] + list(info.get("streams", [])):
        for key in (holder.get("tags") or {}):
            low = str(key).lower()
            if any(hint in low for hint in DRM_KEY_HINTS):
                return "標籤 %s" % key
    low_err = (stderr_text or "").lower()
    for hint in ("drm", "encrypted", "protection"):
        if hint in low_err:
            return "ffprobe 訊息含 %s" % hint
    return None


def parse_int(value):
    """'3' / '3/12' / '03' -> 3；無法解析回 None。"""
    if value is None:
        return None
    text = str(value).strip()
    if not text:
        return None
    head = text.split("/")[0].strip()
    try:
        return int(head)
    except ValueError:
        return None


def parse_year(tags):
    """year 優先，其次 date 的前 4 碼；都不是 4 碼數字就回 None。"""
    for key in ("year", "date"):
        value = tags.get(key)
        if not value:
            continue
        head = str(value).strip()[:4]
        if len(head) == 4 and head.isdigit():
            return int(head)
    return None


def to_int(value):
    try:
        return int(str(value).strip())
    except (TypeError, ValueError):
        return None


def duration_ms(info, audio):
    """毫秒長度：format.duration 優先，其次音訊串流 duration。"""
    for holder in (info.get("format") or {}, audio or {}):
        raw = holder.get("duration")
        if raw in (None, "", "N/A"):
            continue
        try:
            return int(round(float(raw) * 1000))
        except (TypeError, ValueError):
            continue
    return None


def bitrate(info, audio):
    """位元率：format.bit_rate 優先，其次音訊串流 bit_rate。"""
    for holder in (info.get("format") or {}, audio or {}):
        value = to_int(holder.get("bit_rate"))
        if value is not None:
            return value
    return None


# ---------------------------------------------------------------- 轉檔決策

def decide_action(ext, audio):
    """回傳 (action, 說明)。action 只有 'copy' 或 'transcode'。

    原樣複製的條件（工單）：MP3，或 AAC-LC（.m4a / .aac）。
    其餘（FLAC、WAV、ALAC、Opus、HE-AAC…）一律轉 AAC-LC .m4a。
    """
    codec = str(audio.get("codec_name") or "").lower()
    profile = str(audio.get("profile") or "").upper()
    if ext not in COPY_EXTENSIONS:
        return "transcode", "副檔名 %s 不在原樣複製清單" % (ext or "（無）")
    if codec == "mp3":
        return "copy", "MP3"
    if codec == "aac" and profile == "LC":
        return "copy", "AAC-LC"
    if codec == "aac":
        return "transcode", "AAC 但 profile=%s（不是 LC）" % (profile or "未知")
    return "transcode", "codec=%s" % (codec or "未知")


def target_sample_rate(audio):
    rate = to_int(audio.get("sample_rate"))
    if rate in KEEP_SAMPLE_RATES:
        return rate, False
    return FALLBACK_SAMPLE_RATE, True


def target_channels(audio):
    channels = to_int(audio.get("channels"))
    if channels is None:
        return None, False
    if channels > MAX_CHANNELS:
        return MAX_CHANNELS, True
    return channels, False


# ---------------------------------------------------------------- 封面

def extract_cover(src, cover, tmpdir, out_dir):
    """抽出內嵌封面、縮到長邊 ART_LONG_EDGE 的 JPEG，存成 art/<sha>.jpg。

    回傳 (art 檔名, warnings)。失敗時 art 檔名為 None（封面不是必要欄位）。
    """
    warnings = []
    index = cover.get("index")
    if index is None:
        return None, ["封面串流沒有 index，未抽出封面"]
    width = to_int(cover.get("width"))
    height = to_int(cover.get("height"))
    cmd = [FFMPEG, "-v", "error", "-y", "-i", src, "-map", "0:%d" % int(index),
           "-frames:v", "1"]
    if width and height and max(width, height) > ART_LONG_EDGE:
        # ffmpeg 的 force_original_aspect_ratio=decrease 在來源比框小的時候仍會放大，
        # 所以只在長邊真的超過 240 px 時才加 scale。
        cmd += ["-vf", "scale=%d:%d:force_original_aspect_ratio=decrease"
                % (ART_LONG_EDGE, ART_LONG_EDGE)]
    elif not (width and height):
        warnings.append("封面尺寸讀不到，未套用縮放")
    cmd += ["-q:v", str(ART_JPEG_Q), "-fflags", "+bitexact", os.path.join(tmpdir, "cover.jpg")]
    ok, _out, err = run(cmd)
    tmp = os.path.join(tmpdir, "cover.jpg")
    if not ok or not os.path.exists(tmp) or os.path.getsize(tmp) == 0:
        return None, ["封面抽出失敗：%s" % (reason_text(err) or "unknown error")]
    digest = sha256_file(tmp)
    art_dir = os.path.join(out_dir, "art")
    os.makedirs(art_dir, exist_ok=True)
    name = "%s.jpg" % digest
    dest = os.path.join(art_dir, name)
    if not os.path.exists(dest) or sha256_file(dest) != digest:
        move_file(tmp, dest)
    return "art/%s" % name, warnings


# ---------------------------------------------------------------- 單檔處理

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


def write_output(tmp_path, out_path, expected_sha):
    """把暫存輸出放到正式位置；已存在且內容相同就不覆寫。

    回傳值只用在終端輸出統計，不寫進 manifest（manifest 必須逐位元可重現）。
    """
    if os.path.exists(out_path) and sha256_file(out_path) == expected_sha:
        return True
    move_file(tmp_path, out_path)
    return False


def process_file(src, out_dir, args, tmpdir):
    """處理單一來源檔，回傳 (manifest item, unchanged)。

    unchanged 只告訴呼叫端「輸出已存在且內容相同、沒有覆寫」，不寫進 manifest。
    """
    rel = os.path.relpath(src, args.in_dir).replace(os.sep, "/")
    ext = os.path.splitext(src)[1].lower()

    info, probe_err = probe(src)
    drm = drm_reason(info, probe_err)
    if drm:
        raise Skip("疑似受 DRM 保護（%s）" % drm)
    audios = audio_streams(info)
    if not audios:
        raise Skip("沒有音訊軌")
    audio = audios[0]

    warnings = []
    if len(audios) > 1:
        warnings.append("檔案有 %d 條音訊軌，只處理第 1 軌（index=%s）"
                        % (len(audios), audio.get("index")))

    tags = merged_tags(info, audio)
    action, action_reason = decide_action(ext, audio)

    digest = sha256_file(src)
    out_name = uuid_from_sha256(bytes.fromhex(digest)) + (
        ext if action == "copy" else TRANSCODE_EXTENSION)
    out_path = os.path.join(out_dir, out_name)
    tmp_out = os.path.join(tmpdir, "out" + (ext if action == "copy" else TRANSCODE_EXTENSION))
    if os.path.exists(tmp_out):
        os.remove(tmp_out)

    if action == "copy":
        shutil.copyfile(src, tmp_out)
        out_sha = digest          # 原樣複製，位元組與來源相同
    else:
        sample_rate, rate_changed = target_sample_rate(audio)
        channels, channels_changed = target_channels(audio)
        cmd = [FFMPEG, "-v", "error", "-y", "-i", src, "-map", "0:%d" % int(audio["index"]),
               "-c:a", "aac", "-profile:a", "aac_low", "-b:a", "%dk" % args.aac_kbps]
        if rate_changed:
            cmd += ["-ar", str(sample_rate)]
        if channels_changed:
            cmd += ["-ac", str(channels)]
        cmd += ["-map_metadata", "0", "-map_chapters", "-1",
                "-fflags", "+bitexact", "-flags:a", "+bitexact", tmp_out]
        ok, _out, err = run(cmd)
        if not ok or not os.path.exists(tmp_out) or os.path.getsize(tmp_out) == 0:
            raise Skip("轉檔失敗：%s" % (reason_text(err) or "unknown error"))
        out_sha = sha256_file(tmp_out)

    out_size = os.path.getsize(tmp_out)
    unchanged = write_output(tmp_out, out_path, out_sha)

    # 輸出檔的實際資訊（複製檔就是來源檔本身）
    if action == "copy":
        out_info, out_audio = info, audio
    else:
        out_info, _probe_err = probe(out_path)
        out_audios = audio_streams(out_info)
        out_audio = out_audios[0] if out_audios else {}

    covers = cover_streams(info)
    art_name = None
    if covers:
        art_name, cover_warnings = extract_cover(src, covers[0], tmpdir, out_dir)
        warnings += cover_warnings

    item = {
        "source": rel,
        "action": action,
        "action_reason": action_reason,
        "title": tags.get("title"),
        "artist": tags.get("artist"),
        "album": tags.get("album"),
        "album_artist": tags.get("album_artist"),
        "track": parse_int(tags.get("track")),
        "disc": parse_int(tags.get("disc")),
        "year": parse_year(tags),
        "genre": tags.get("genre"),
        "duration_ms": duration_ms(out_info, out_audio),
        "codec": out_audio.get("codec_name"),
        "profile": out_audio.get("profile"),
        "sample_rate": to_int(out_audio.get("sample_rate")),
        "channels": to_int(out_audio.get("channels")),
        "bitrate": bitrate(out_info, out_audio),
        "output": out_name,
        "art": art_name,
        "sha256": out_sha,
        "bytes": out_size,
        "warnings": warnings,
    }
    return item, unchanged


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


def sort_key(item):
    """依專輯 → disc → track → title → 來源路徑排序（缺值排最後，結果可重現）。"""
    album = item.get("album")
    title = item.get("title")
    return (
        0 if album is not None else 1,
        album.lower() if album else "",
        item["disc"] if item["disc"] is not None else 10 ** 9,
        item["track"] if item["track"] is not None else 10 ** 9,
        title.lower() if title else "",
        item["source"],
    )


def main(argv=None):
    parser = argparse.ArgumentParser(
        prog="prep_music.py",
        description="把資料夾裡的音樂整理成錶端可播放的檔案與 manifest.json。",
    )
    parser.add_argument("--in", dest="in_dir", required=True, help="來源資料夾")
    parser.add_argument("--out", dest="out_dir", required=True, help="輸出資料夾")
    parser.add_argument("--aac-kbps", type=int, default=192, help="轉 AAC-LC 的位元率 kbps（預設 192）")
    parser.add_argument("--fixed-time", action="store_true",
                        help="manifest 的 generated_at 固定為 %s，讓 manifest 逐位元可重現" % FIXED_TIME)
    args = parser.parse_args(argv)

    if not os.path.isdir(args.in_dir):
        parser.error("--in 必須是存在的資料夾：%s" % args.in_dir)
    if args.aac_kbps < 1:
        parser.error("--aac-kbps 必須 >= 1")
    for tool in (FFMPEG, FFPROBE):
        if not os.path.exists(tool):
            parser.error("找不到 %s，此工具需要本機的 ffmpeg / ffprobe" % tool)

    os.makedirs(args.out_dir, exist_ok=True)
    files = collect_files(args.in_dir, args.out_dir)

    items = []
    skipped = []
    unchanged_count = 0
    tmpdir = tempfile.mkdtemp(prefix="prep_music_")
    try:
        for path in files:
            try:
                item, unchanged = process_file(path, args.out_dir, args, tmpdir)
                items.append(item)
                if unchanged:
                    unchanged_count += 1
            except Skip as exc:
                rel = os.path.relpath(path, args.in_dir).replace(os.sep, "/")
                skipped.append({"source": rel, "reason": str(exc)})
            except Exception as exc:      # noqa: BLE001 - 單檔失敗不該中止整批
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

    items.sort(key=sort_key)
    skipped.sort(key=lambda entry: entry["source"])

    generated_at = FIXED_TIME if args.fixed_time else \
        datetime.now(timezone.utc).astimezone().isoformat(timespec="seconds")

    manifest = {
        "schema_version": 1,
        "generated_at": generated_at,
        "source_dir": os.path.abspath(args.in_dir),
        "output_dir": os.path.abspath(args.out_dir),
        "settings": {
            "aac_kbps": args.aac_kbps,
            "art_long_edge": ART_LONG_EDGE,
            "fixed_time": bool(args.fixed_time),
        },
        "items": items,
        "skipped": skipped,
    }
    manifest_path = os.path.join(args.out_dir, "manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as fh:
        json.dump(manifest, fh, ensure_ascii=False, indent=2)
        fh.write("\n")

    print("來源檔案：%d" % len(files))
    print("成功處理：%d（其中 %d 個輸出已存在且內容相同，未覆寫）" % (len(items), unchanged_count))
    print("略過：%d" % len(skipped))
    for entry in skipped:
        print("  - 略過 %s：%s" % (entry["source"], entry["reason"]))
    print("manifest：%s" % manifest_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
