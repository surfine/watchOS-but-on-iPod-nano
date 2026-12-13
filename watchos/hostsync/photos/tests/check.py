#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""check.py — 對 prep_photos.py 的輸出做斷言檢查。

用法：check.py WORK_DIR
WORK_DIR 底下應該有 src/ noise_only/ out/ out2/ out3/ out4/
"""

import hashlib
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

import prep_photos                     # noqa: E402  （測試直接重用工具本身的函式）
import fixtures                        # noqa: E402

SIPS = "/usr/bin/sips"

RESULTS = []


def check(name, ok, detail=""):
    RESULTS.append((bool(ok), name, detail))
    print("%s %s%s" % ("PASS" if ok else "FAIL", name, ("  — " + detail) if detail else ""))
    return bool(ok)


def sips_dims(path):
    proc = subprocess.run([SIPS, "-g", "pixelWidth", "-g", "pixelHeight", path],
                          capture_output=True, text=True)
    dims = {}
    for line in proc.stdout.splitlines():
        if ":" in line:
            key, value = line.split(":", 1)
            dims[key.strip()] = value.strip()
    return int(dims["pixelWidth"]), int(dims["pixelHeight"])


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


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
    out4 = os.path.join(work, "out4")

    print("\n===== 1. manifest 結構與必要欄位 =====")
    manifest = load_manifest(out)
    for key in ("schema_version", "generated_at", "source_dir", "output_dir",
                "settings", "items", "skipped"):
        check("manifest 有頂層欄位 %s" % key, key in manifest)
    required = ("source", "output", "width", "height", "bytes", "quality",
                "sha256", "captured_at")
    missing = [item["source"] for item in manifest["items"]
               if any(key not in item for key in required)]
    check("每個 item 都有必要欄位 %s" % ", ".join(required), not missing,
          "缺少欄位：%s" % missing if missing else "共 %d 個 item" % len(manifest["items"]))
    types_ok = all(isinstance(item["width"], int) and isinstance(item["height"], int)
                   and isinstance(item["bytes"], int) and isinstance(item["quality"], int)
                   and isinstance(item["sha256"], str)
                   for item in manifest["items"])
    check("item 欄位型別正確（int / str）", types_ok)

    print("\n===== 2. 長邊與大小限制 =====")
    long_edge = manifest["settings"]["long_edge"]
    max_bytes = manifest["settings"]["max_bytes"]
    bad_edge = [i["source"] for i in manifest["items"]
                if max(i["width"], i["height"]) > long_edge]
    check("所有輸出長邊 <= %d px" % long_edge, not bad_edge, str(bad_edge))
    bad_size = [i["source"] for i in manifest["items"] if i["bytes"] > max_bytes]
    check("所有輸出大小 <= %d bytes" % max_bytes, not bad_size, str(bad_size))
    mismatch = []
    for item in manifest["items"]:
        path = os.path.join(out, item["output"])
        if not os.path.exists(path):
            mismatch.append(item["source"] + "（檔案不存在）")
            continue
        if os.path.getsize(path) != item["bytes"]:
            mismatch.append(item["source"] + "（bytes 不符）")
        if sips_dims(path) != (item["width"], item["height"]):
            mismatch.append(item["source"] + "（尺寸不符）")
    check("manifest 記錄與實際檔案一致", not mismatch, str(mismatch))

    print("\n===== 3. 檔名冪等 =====")
    bad_name = []
    for item in manifest["items"]:
        source_path = os.path.join(src, item["source"])
        expect = prep_photos.uuid_from_sha256(
            bytes.fromhex(sha256_file(source_path))) + ".jpg"
        if item["output"] != expect:
            bad_name.append("%s: %s != %s" % (item["source"], item["output"], expect))
    check("檔名 = sha256(來源內容) 轉出的 UUID", not bad_name, str(bad_name))
    check("輸出檔名格式為 UUID.jpg",
          all(len(i["output"]) == 40 and i["output"].endswith(".jpg")
              for i in manifest["items"]))

    manifest2 = load_manifest(out2)
    names1 = sorted(i["output"] for i in manifest["items"])
    names2 = sorted(i["output"] for i in manifest2["items"])
    check("重跑後檔名集合完全相同", names1 == names2)
    diff = []
    for item in manifest["items"]:
        p1 = os.path.join(out, item["output"])
        p2 = os.path.join(out2, item["output"])
        if not os.path.exists(p2) or sha256_file(p1) != sha256_file(p2):
            diff.append(item["output"])
    check("重跑後輸出內容相同（位元組一致）", not diff, str(diff))

    print("\n===== 4. manifest 內容正確性 =====")
    bad_sha = [i["source"] for i in manifest["items"]
               if sha256_file(os.path.join(out, i["output"])) != i["sha256"]]
    check("輸出 sha256 與 manifest 相符", not bad_sha, str(bad_sha))
    by_src = items_by_source(manifest)
    item6 = by_src.get("oriented6.jpg")
    if check("manifest 含有 oriented6.jpg", item6 is not None):
        check("EXIF DateTimeOriginal 被讀出",
              item6["captured_at"] == "2020-03-04T12:34:56",
              "captured_at=%s source=%s" % (item6["captured_at"], item6["captured_at_source"]))
    item1 = by_src.get("oriented1.jpg")
    if check("manifest 含有 oriented1.jpg", item1 is not None):
        check("oriented1.jpg 的拍攝時間正確",
              item1["captured_at"] == "2021-07-08T09:10:11",
              "captured_at=%s" % item1["captured_at"])
    check("來源相對路徑記錄正確（子目錄）",
          "sub/nested.png" in by_src, "keys=%s" % sorted(by_src.keys()))

    print("\n===== 5. 非圖片略過 =====")
    skipped = {entry["source"]: entry["reason"] for entry in manifest["skipped"]}
    check("notes.txt 被略過並記錄", "notes.txt" in skipped, skipped.get("notes.txt", ""))
    check("sub/readme.md 被略過並記錄", "sub/readme.md" in skipped, skipped.get("sub/readme.md", ""))
    check("略過原因有標明不是圖片",
          all("不是圖片" in skipped.get(name, "") for name in ("notes.txt", "sub/readme.md")))
    check("非圖片沒有產生輸出檔",
          all(i["source"] not in ("notes.txt", "sub/readme.md") for i in manifest["items"]))

    print("\n===== 6. EXIF 方向 =====")
    for name, expect in (("oriented6.jpg", (360, 480)),
                         ("oriented8.jpg", (360, 480)),
                         ("oriented1.jpg", (480, 360))):
        item = by_src.get(name)
        if item is None:
            check("%s 有被轉換" % name, False)
            continue
        check("%s 輸出尺寸 = %s（方向已套用後再縮）" % (name, str(expect)),
              (item["width"], item["height"]) == expect,
              "實際 %sx%s" % (item["width"], item["height"]))
    bad_orient = []
    for item in manifest["items"]:
        path = os.path.join(out, item["output"])
        orientation = prep_photos.read_exif(path).get(0x0112, 1)
        if orientation != 1:
            bad_orient.append("%s=%s" % (item["source"], orientation))
    check("所有輸出的 EXIF Orientation 都是 1", not bad_orient, str(bad_orient))

    print("\n===== 7. 小圖不放大 =====")
    small = by_src.get("small.png")
    if check("manifest 含有 small.png", small is not None):
        check("small.png 維持 120x90（沒有被 sips -Z 放大）",
              (small["width"], small["height"]) == (120, 90),
              "實際 %sx%s" % (small["width"], small["height"]))

    print("\n===== 8. 超過大小上限時降低品質 =====")
    manifest3 = load_manifest(out3)
    item3 = items_by_source(manifest3).get("gradient.png")
    if check("out3 有 gradient.png 的紀錄", item3 is not None):
        check("品質有往下降到 80 以下", item3["quality"] < 80, "quality=%s" % item3["quality"])
        check("重試過不止一次", len(item3["attempts"]) > 1,
              "attempts=%s" % item3["attempts"])
        check("降品質後大小 <= 50000", item3["bytes"] <= 50000, "bytes=%s" % item3["bytes"])

    print("\n===== 9. 品質降到 40 仍過大就略過 =====")
    manifest4 = load_manifest(out4)
    check("out4 沒有成功的項目", len(manifest4["items"]) == 0,
          "items=%d" % len(manifest4["items"]))
    reasons = [entry["reason"] for entry in manifest4["skipped"]]
    check("略過原因提到 max-bytes",
          any("max-bytes" in reason for reason in reasons), str(reasons))

    print("\n===== 10. sips 旋轉/鏡射語意（方向對照表） =====")
    probe = os.path.join(work, "probe")
    os.makedirs(probe, exist_ok=True)
    mini = os.path.join(probe, "mini.png")
    # 2x2：左上紅、右上綠、左下藍、右下白
    fixtures.write_png(mini, 2, 2, lambda x, y: {(0, 0): (255, 0, 0), (1, 0): (0, 255, 0),
                                                 (0, 1): (0, 0, 255), (1, 1): (255, 255, 255)}[(x, y)])
    base = fixtures.sips_to_bmp(mini, os.path.join(probe, "base.bmp"))
    _, _, base_rows = fixtures.read_bmp(base)
    check("基準影像為 2x2 四色", base_rows == [[(255, 0, 0), (0, 255, 0)],
                                             [(0, 0, 255), (255, 255, 255)]],
          str(base_rows))

    rot90 = fixtures.sips_to_bmp(mini, os.path.join(probe, "rot90.bmp"), ["-r", "90"])
    _, _, rot90_rows = fixtures.read_bmp(rot90)
    # 順時針 90 度後，原本的「上列」會變成「右欄」
    check("sips -r 90 是順時針",
          rot90_rows == [[(0, 0, 255), (255, 0, 0)], [(255, 255, 255), (0, 255, 0)]],
          str(rot90_rows))

    flipv = fixtures.sips_to_bmp(mini, os.path.join(probe, "flipv.bmp"), ["-f", "vertical"])
    _, _, flipv_rows = fixtures.read_bmp(flipv)
    check("sips -f vertical 是上下鏡射",
          flipv_rows == [[(0, 0, 255), (255, 255, 255)], [(255, 0, 0), (0, 255, 0)]],
          str(flipv_rows))

    # 轉置（EXIF orientation 5）= 上下鏡射 + 順時針 90 度
    step1 = fixtures.sips_to_bmp(mini, os.path.join(probe, "s1.bmp"), ["-f", "vertical"])
    transpose = fixtures.sips_to_bmp(step1, os.path.join(probe, "s2.bmp"), ["-r", "90"])
    _, _, tr_rows = fixtures.read_bmp(transpose)
    expected_transpose = [[(255, 0, 0), (0, 0, 255)], [(0, 255, 0), (255, 255, 255)]]
    check("flip vertical + rotate 90cw = 轉置（EXIF orientation 5）",
          tr_rows == expected_transpose, str(tr_rows))
    check("工具的 orientation 5 對應到 (vertical, 90)",
          prep_photos.ORIENTATION_TRANSFORMS[5] == ("vertical", 90),
          str(prep_photos.ORIENTATION_TRANSFORMS[5]))

    # 副轉置（EXIF orientation 7）= 左右鏡射 + 順時針 90 度
    step3 = fixtures.sips_to_bmp(mini, os.path.join(probe, "s3.bmp"), ["-f", "horizontal"])
    transverse = fixtures.sips_to_bmp(step3, os.path.join(probe, "s4.bmp"), ["-r", "90"])
    _, _, tv_rows = fixtures.read_bmp(transverse)
    expected_transverse = [[(255, 255, 255), (0, 255, 0)], [(0, 0, 255), (255, 0, 0)]]
    check("flip horizontal + rotate 90cw = 副轉置（EXIF orientation 7）",
          tv_rows == expected_transverse, str(tv_rows))
    check("工具的 orientation 7 對應到 (horizontal, 90)",
          prep_photos.ORIENTATION_TRANSFORMS[7] == ("horizontal", 90),
          str(prep_photos.ORIENTATION_TRANSFORMS[7]))
    check("工具的 orientation 6 對應到 (None, 90) = 順時針 90 度",
          prep_photos.ORIENTATION_TRANSFORMS[6] == (None, 90),
          str(prep_photos.ORIENTATION_TRANSFORMS[6]))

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
