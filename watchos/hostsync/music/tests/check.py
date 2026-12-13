#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""check.py — 對 prep_music.py 的輸出做斷言檢查。

用法：check.py WORK_DIR
WORK_DIR 底下應該有 src/ out/ out2/ out3/ 與 manifest_run1.json
"""

import hashlib
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

import prep_music                     # noqa: E402  （測試直接重用工具本身的函式）

SIPS = "/usr/bin/sips"

RESULTS = []

# 依工單排序規則（專輯 → disc → track → title → 來源路徑）應得的順序
EXPECTED_ORDER = [
    "albumA/01.mp3",
    "albumA/02.mp3",
    "albumB/02.wav",
    "albumB/01.flac",
    "misc/hi.flac",
    "misc/six.flac",
    "misc/cover_small.mp3",
    "misc/lc.m4a",
    "misc/alac.m4a",
]

REQUIRED_ITEM_FIELDS = (
    "title", "artist", "album", "album_artist", "track", "disc", "year", "genre",
    "duration_ms", "codec", "sample_rate", "channels", "bitrate",
    "output", "art", "sha256",
)

TAG_FIELDS = ("title", "artist", "album", "album_artist", "track", "disc", "year", "genre")


def check(name, ok, detail=""):
    RESULTS.append((bool(ok), name, detail))
    print("%s %s%s" % ("PASS" if ok else "FAIL", name, ("  — " + detail) if detail else ""))
    return bool(ok)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def sips_dims(path):
    proc = subprocess.run([SIPS, "-g", "pixelWidth", "-g", "pixelHeight", path],
                          capture_output=True, text=True)
    dims = {}
    for line in proc.stdout.splitlines():
        if ":" in line:
            key, value = line.split(":", 1)
            dims[key.strip()] = value.strip()
    return int(dims["pixelWidth"]), int(dims["pixelHeight"])


def load_manifest(out_dir):
    with open(os.path.join(out_dir, "manifest.json"), encoding="utf-8") as fh:
        return json.load(fh)


def items_by_source(manifest):
    return {item["source"]: item for item in manifest["items"]}


def main(work):
    src = os.path.join(work, "src")
    out = os.path.join(work, "out")
    out2 = os.path.join(work, "out2")
    out3 = os.path.join(work, "out3")

    manifest = load_manifest(out)
    by_src = items_by_source(manifest)

    print("\n===== 1. manifest 結構與必要欄位 =====")
    for key in ("schema_version", "generated_at", "source_dir", "output_dir",
                "settings", "items", "skipped"):
        check("manifest 有頂層欄位 %s" % key, key in manifest)
    missing = [item["source"] for item in manifest["items"]
               if any(key not in item for key in REQUIRED_ITEM_FIELDS)]
    check("每個 item 都有工單要求的欄位", not missing,
          "缺少欄位：%s" % missing if missing else "共 %d 個 item" % len(manifest["items"]))
    bad_sha = [i["source"] for i in manifest["items"]
               if sha256_file(os.path.join(out, i["output"])) != i["sha256"]]
    check("輸出 sha256 與 manifest 相符", not bad_sha, str(bad_sha))
    bad_size = [i["source"] for i in manifest["items"]
                if os.path.getsize(os.path.join(out, i["output"])) != i["bytes"]]
    check("輸出檔大小與 manifest 相符", not bad_size, str(bad_size))
    bad_name = []
    for item in manifest["items"]:
        expect = prep_music.uuid_from_sha256(
            bytes.fromhex(sha256_file(os.path.join(src, item["source"]))))
        ext = os.path.splitext(item["output"])[1]
        if item["output"] != expect + ext:
            bad_name.append(item["source"])
    check("檔名 = sha256(來源內容) 轉出的 UUID + 副檔名", not bad_name, str(bad_name))
    check("manifest 的 generated_at 使用 --fixed-time 的固定值",
          manifest["generated_at"] == prep_music.FIXED_TIME, manifest["generated_at"])

    print("\n===== 2. MP3 / AAC-LC 原樣複製（sha 相同） =====")
    for name in ("albumA/01.mp3", "albumA/02.mp3", "misc/lc.m4a", "misc/cover_small.mp3"):
        item = by_src.get(name)
        if not check("manifest 含有 %s" % name, item is not None):
            continue
        src_sha = sha256_file(os.path.join(src, name))
        out_sha = sha256_file(os.path.join(out, item["output"]))
        check("%s 原樣複製：輸出 sha256 與來源相同" % name, src_sha == out_sha,
              "%s vs %s" % (src_sha[:16], out_sha[:16]))
        check("%s 動作記為 copy" % name, item["action"] == "copy", item["action"])
        check("%s 保留原副檔名" % name,
              os.path.splitext(item["output"])[1] == os.path.splitext(name)[1],
              item["output"])
    check("AAC-LC 檔的 codec 仍是 aac / profile LC",
          by_src["misc/lc.m4a"]["codec"] == "aac" and by_src["misc/lc.m4a"]["profile"] == "LC",
          "%s / %s" % (by_src["misc/lc.m4a"]["codec"], by_src["misc/lc.m4a"]["profile"]))

    print("\n===== 3. FLAC / WAV / ALAC 轉 AAC-LC =====")
    for name in ("albumB/02.wav", "albumB/01.flac", "misc/hi.flac",
                 "misc/six.flac", "misc/alac.m4a"):
        item = by_src.get(name)
        if not check("manifest 含有 %s" % name, item is not None):
            continue
        check("%s 動作記為 transcode" % name, item["action"] == "transcode", item["action"])
        check("%s 輸出為 .m4a / AAC-LC" % name,
              item["output"].endswith(".m4a") and item["codec"] == "aac"
              and item["profile"] == "LC",
              "%s codec=%s profile=%s" % (item["output"], item["codec"], item["profile"]))
        check("%s 輸出內容與來源不同（有真的重編）" % name,
              sha256_file(os.path.join(out, item["output"]))
              != sha256_file(os.path.join(src, name)))
        check("%s 輸出沒有內嵌封面（封面另存 art/）" % name, item["art"] is None,
              str(item["art"]))
    check("96 kHz 來源轉成 44.1 kHz", by_src["misc/hi.flac"]["sample_rate"] == 44100,
          str(by_src["misc/hi.flac"]["sample_rate"]))
    check("44.1 kHz 來源維持 44.1 kHz",
          by_src["albumB/02.wav"]["sample_rate"] == 44100,
          str(by_src["albumB/02.wav"]["sample_rate"]))
    check("6 聲道來源降到 2 聲道", by_src["misc/six.flac"]["channels"] == 2,
          str(by_src["misc/six.flac"]["channels"]))
    check("所有輸出聲道數 <= 2",
          all(i["channels"] is not None and i["channels"] <= 2 for i in manifest["items"]),
          str(sorted({i["channels"] for i in manifest["items"]})))
    check("所有輸出的取樣率都是 44100 或 48000",
          all(i["sample_rate"] in (44100, 48000) for i in manifest["items"]),
          str(sorted({i["sample_rate"] for i in manifest["items"]})))
    check("duration_ms 為正整數",
          all(isinstance(i["duration_ms"], int) and i["duration_ms"] > 0
              for i in manifest["items"]))

    print("\n===== 4. 缺標籤填 null（不從檔名猜） =====")
    bare = by_src.get("albumB/01.flac")
    if check("manifest 含有 albumB/01.flac", bare is not None):
        not_null = [key for key in TAG_FIELDS if bare[key] is not None]
        check("無標籤的檔案所有標籤欄位都是 null", not not_null, str(not_null))
        check("title 沒有從檔名 01.flac 猜出來", bare["title"] is None, str(bare["title"]))
    full = by_src.get("albumA/01.mp3")
    if check("manifest 含有 albumA/01.mp3", full is not None):
        check("完整標籤被讀出：title", full["title"] == "Alpha One", str(full["title"]))
        check("完整標籤被讀出：artist", full["artist"] == "Artist A", str(full["artist"]))
        check("完整標籤被讀出：album", full["album"] == "Album A", str(full["album"]))
        check("完整標籤被讀出：album_artist",
              full["album_artist"] == "Album Artist A", str(full["album_artist"]))
        check("track '1/10' 解析為 1", full["track"] == 1, str(full["track"]))
        check("disc '1/2' 解析為 1", full["disc"] == 1, str(full["disc"]))
        check("date '2019' 解析為 year 2019", full["year"] == 2019, str(full["year"]))
        check("genre 被讀出", full["genre"] == "Pop", str(full["genre"]))
    partial = by_src.get("albumB/02.wav")
    if check("manifest 含有 albumB/02.wav", partial is not None):
        check("部分標籤：沒有的欄位是 null",
              partial["artist"] is None and partial["album_artist"] is None
              and partial["genre"] is None and partial["year"] is None,
              json.dumps({k: partial[k] for k in TAG_FIELDS}, ensure_ascii=False))
        check("部分標籤：有的欄位正確",
              partial["title"] == "Beta Two" and partial["album"] == "Album B"
              and partial["track"] == 2)

    print("\n===== 5. 封面：長邊 240 px、同一張只存一份 =====")
    art_files = sorted(os.listdir(os.path.join(out, "art")))
    check("art/ 內只有 2 個檔（大封面一份 + 小封面一份）", len(art_files) == 2, str(art_files))
    a1 = by_src["albumA/01.mp3"]
    a2 = by_src["albumA/02.mp3"]
    check("兩首共用同一張封面 → manifest 指向同一個 art 檔", a1["art"] == a2["art"],
          "%s / %s" % (a1["art"], a2["art"]))
    check("沒有封面的檔案 art 為 null",
          all(by_src[name]["art"] is None
              for name in ("albumB/01.flac", "albumB/02.wav", "misc/lc.m4a",
                           "misc/hi.flac", "misc/six.flac", "misc/alac.m4a")))
    for item in manifest["items"]:
        if item["art"] is None:
            continue
        art_path = os.path.join(out, item["art"])
        check("%s 的 art 檔存在" % item["source"], os.path.exists(art_path), item["art"])
        check("%s 的 art 檔名 = 內容 sha256 + .jpg" % item["source"],
              os.path.basename(item["art"]) == sha256_file(art_path) + ".jpg",
              item["art"])
        dims = sips_dims(art_path)
        check("%s 的 art 長邊 <= 240 px（實際 %dx%d）" % (item["source"], dims[0], dims[1]),
              max(dims) <= 240)
    big_dims = sips_dims(os.path.join(out, a1["art"]))
    check("400x300 的封面縮成 240x180", big_dims == (240, 180), str(big_dims))
    small_dims = sips_dims(os.path.join(out, by_src["misc/cover_small.mp3"]["art"]))
    check("100x80 的小封面沒有被放大", small_dims == (100, 80), str(small_dims))
    check("art 檔是 JPEG",
          all(open(os.path.join(out, "art", name), "rb").read(3) == b"\xff\xd8\xff"
              for name in art_files))

    print("\n===== 6. 非音訊檔被略過 =====")
    skipped = {entry["source"]: entry["reason"] for entry in manifest["skipped"]}
    for name in ("notes.txt", "sub/readme.md", "misc/junk.m4a"):
        check("%s 被略過並記錄原因" % name, name in skipped, skipped.get(name, ""))
        check("%s 的原因提到 ffprobe" % name, "ffprobe" in skipped.get(name, ""),
              skipped.get(name, ""))
    check("略過的檔案沒有出現在 items",
          not any(i["source"] in ("notes.txt", "sub/readme.md", "misc/junk.m4a")
                  for i in manifest["items"]))
    check("略過原因不是空字串", all(reason.strip() for reason in skipped.values()))

    print("\n===== 7. 排序（專輯 → disc → track → title） =====")
    actual_order = [item["source"] for item in manifest["items"]]
    check("manifest 順序符合預期", actual_order == EXPECTED_ORDER,
          "實際：%s" % actual_order if actual_order != EXPECTED_ORDER else "")
    check("無專輯的檔案排在有專輯的後面",
          [i["source"] for i in manifest["items"] if i["album"] is None]
          == ["albumB/01.flac", "misc/hi.flac", "misc/six.flac",
              "misc/cover_small.mp3", "misc/lc.m4a", "misc/alac.m4a"])

    print("\n===== 8. 重跑逐位元相同 =====")
    with open(os.path.join(work, "manifest_run1.json"), "rb") as fh:
        run1 = fh.read()
    with open(os.path.join(out, "manifest.json"), "rb") as fh:
        run2 = fh.read()
    check("重跑同一個輸出目錄：manifest 逐位元相同", run1 == run2,
          "%d bytes vs %d bytes" % (len(run1), len(run2)))
    manifest2 = load_manifest(out2)
    check("跑到另一個輸出目錄：items 完全相同",
          manifest["items"] == manifest2["items"])
    check("跑到另一個輸出目錄：skipped 完全相同",
          manifest["skipped"] == manifest2["skipped"])
    diff = []
    for item in manifest["items"]:
        p1 = os.path.join(out, item["output"])
        p2 = os.path.join(out2, item["output"])
        if not os.path.exists(p2) or sha256_file(p1) != sha256_file(p2):
            diff.append(item["output"])
    check("跑到另一個輸出目錄：輸出檔位元組相同", not diff, str(diff))
    names1 = sorted(i["output"] for i in manifest["items"])
    names2 = sorted(i["output"] for i in manifest2["items"])
    check("重跑後檔名集合完全相同", names1 == names2)
    art2 = sorted(os.listdir(os.path.join(out2, "art")))
    check("重跑後 art/ 檔案集合相同", art_files == art2, str(art2))

    print("\n===== 9. --aac-kbps 會改變轉檔設定 =====")
    manifest3 = load_manifest(out3)
    check("settings 記錄 aac_kbps=128", manifest3["settings"]["aac_kbps"] == 128,
          str(manifest3["settings"]))
    item3 = items_by_source(manifest3).get("albumB/02.wav")
    if check("out3 有 albumB/02.wav", item3 is not None):
        check("128 kbps 的輸出與 192 kbps 不同",
              item3["sha256"] != by_src["albumB/02.wav"]["sha256"])
        check("128 kbps 的位元率低於 192 kbps",
              item3["bitrate"] < by_src["albumB/02.wav"]["bitrate"],
              "%s vs %s" % (item3["bitrate"], by_src["albumB/02.wav"]["bitrate"]))
        check("原樣複製的檔案不受 --aac-kbps 影響",
              items_by_source(manifest3)["albumA/01.mp3"]["sha256"]
              == by_src["albumA/01.mp3"]["sha256"])

    failed = [name for ok, name, _ in RESULTS if not ok]
    print("\n===== 結果 =====")
    print("檢查項目：%d，失敗：%d" % (len(RESULTS), len(failed)))
    for name in failed:
        print("  FAILED: %s" % name)
    return 1 if failed else 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("用法：check.py WORK_DIR")
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
