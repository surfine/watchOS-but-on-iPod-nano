#!/usr/bin/env python3
"""
Generate missing @1x icons for iOS 7.1.2 (iPhone3,1 @2x) Settings and PreferenceBundles:
1. Scans Preferences.app, PreferenceBundles, Preferences.framework, and PreferencesUI.framework.
2. For every *@2x.png / *@2x~iphone.png / *@2x~ipod.png missing a @1x counterpart:
   - Uncrushes Apple CgBI PNGs to standard RGBA PNG (via xcrun pngcrush with pure-Python fallback).
   - Downsamples by 50% to @1x PNG (via macOS sips with Pillow fallback).
   - When only foo@2x~iphone.png exists, creates both foo~iphone.png and foo.png.
3. Prints summary counts and inspects Settings*.plist, .artwork, and .car asset catalogs.
"""
import argparse
import os
import pathlib
import shutil
import struct
import subprocess
import tempfile
import zlib

TARGET_SUBDIRS = (
    "Applications/Preferences.app",
    "System/Library/PreferenceBundles",
    "System/Library/PrivateFrameworks/Preferences.framework",
    "System/Library/PrivateFrameworks/PreferencesUI.framework",
)


def is_cgbi_png(raw: bytes) -> bool:
    return len(raw) > 24 and raw[:8] == b"\x89PNG\r\n\x1a\n" and b"CgBI" in raw[:64]


def png_dimensions(raw: bytes):
    """Read width and height from a standard or CgBI PNG IHDR chunk."""
    if len(raw) < 33 or raw[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    pos = 8
    while pos + 12 <= len(raw):
        length = struct.unpack_from(">I", raw, pos)[0]
        ctype = raw[pos + 4:pos + 8]
        if ctype == b"IHDR" and length >= 8 and pos + 8 + length <= len(raw):
            w, h = struct.unpack_from(">2I", raw, pos + 8)
            return (w, h)
        pos += 12 + length
    return None


def uncrush_cgbi_pure_python(raw: bytes) -> bytes | None:
    """Pure-Python Apple CgBI PNG uncrusher (strips CgBI, re-wraps raw deflate, converts BGRA->RGBA)."""
    if not is_cgbi_png(raw):
        return raw

    pos = 8
    ihdr_data = None
    idat_chunks = []
    other_chunks = []

    while pos + 12 <= len(raw):
        length = struct.unpack_from(">I", raw, pos)[0]
        ctype = raw[pos + 4:pos + 8]
        cdata = raw[pos + 8:pos + 8 + length]
        pos += 12 + length
        if ctype == b"CgBI":
            continue
        elif ctype == b"IHDR":
            ihdr_data = cdata
        elif ctype == b"IDAT":
            idat_chunks.append(cdata)
        elif ctype == b"IEND":
            break
        else:
            other_chunks.append((ctype, cdata))

    if not ihdr_data or len(ihdr_data) < 13 or not idat_chunks:
        return None

    w, h, bit_depth, color_type = struct.unpack_from(">2IBB", ihdr_data, 0)
    try:
        decomp = zlib.decompress(b"".join(idat_chunks), -15)
    except Exception:
        return None

    # Swap B/R channels and un-premultiply alpha for 8-bit TrueColor+Alpha (6) or TrueColor (2)
    if bit_depth == 8 and color_type in (2, 6):
        bpp = 4 if color_type == 6 else 3
        stride = 1 + w * bpp
        if len(decomp) != h * stride:
            return None
        out = bytearray(decomp)
        for y in range(h):
            row_start = y * stride + 1
            for x in range(w):
                px = row_start + x * bpp
                b, g, r = out[px], out[px + 1], out[px + 2]
                if bpp == 4:
                    a = out[px + 3]
                    if 0 < a < 255:
                        r = min(255, (r * 255 + a // 2) // a)
                        g = min(255, (g * 255 + a // 2) // a)
                        b = min(255, (b * 255 + a // 2) // a)
                out[px] = r
                out[px + 1] = g
                out[px + 2] = b
        recomp = zlib.compress(bytes(out), 6)
    else:
        recomp = zlib.compress(decomp, 6)

    def make_chunk(ctype: bytes, cdata: bytes) -> bytes:
        crc = zlib.crc32(ctype + cdata) & 0xFFFFFFFF
        return struct.pack(">I", len(cdata)) + ctype + cdata + struct.pack(">I", crc)

    parts = [b"\x89PNG\r\n\x1a\n", make_chunk(b"IHDR", ihdr_data)]
    for ct, cd in other_chunks:
        parts.append(make_chunk(ct, cd))
    parts.append(make_chunk(b"IDAT", recomp))
    parts.append(make_chunk(b"IEND", b""))
    return b"".join(parts)


def derive_1x_targets(src: pathlib.Path) -> list[pathlib.Path]:
    name = src.name
    if "@2x" not in name or not name.lower().endswith(".png"):
        return []
    targets = []
    t1 = src.with_name(name.replace("@2x", ""))
    if t1 != src:
        targets.append(t1)
    # If the source carries a ~iphone suffix, also emit the unsuffixed base name for @1x UIKit lookups
    if "@2x~iphone." in name:
        t2 = src.with_name(name.replace("@2x~iphone.", "."))
        if t2 != src and t2 not in targets:
            targets.append(t2)
    return targets


def downsample_png(src: pathlib.Path, dst: pathlib.Path, tmp_dir: pathlib.Path, has_sips: bool, has_xcrun: bool) -> bool:
    raw = src.read_bytes()
    dims = png_dimensions(raw)
    if not dims:
        return False
    w, h = dims
    if w < 4 or h < 4 or w > 2048 or h > 2048:
        return False
    nw = max(1, (w + 1) // 2)
    nh = max(1, (h + 1) // 2)

    work_src = src
    tmp_clean = tmp_dir / "clean.png"
    if is_cgbi_png(raw):
        converted = False
        if has_xcrun:
            res = subprocess.run(
                ["xcrun", "-sdk", "iphoneos", "pngcrush", "-revert-iphone-optimizations", "-q", str(src), str(tmp_clean)],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
            if res.returncode == 0 and tmp_clean.is_file() and tmp_clean.stat().st_size > 32:
                work_src = tmp_clean
                converted = True
        if not converted:
            unc = uncrush_cgbi_pure_python(raw)
            if unc:
                tmp_clean.write_bytes(unc)
                work_src = tmp_clean

    if has_sips:
        res = subprocess.run(
            ["sips", "-z", str(nh), str(nw), str(work_src), "--out", str(dst)],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        if res.returncode == 0 and dst.is_file() and dst.stat().st_size > 32:
            return True

    # Pillow fallback (also supports local Linux tests)
    try:
        from PIL import Image
        with Image.open(work_src) as im:
            resized = im.resize((nw, nh), Image.Resampling.LANCZOS)
            resized.save(dst, format="PNG")
        return dst.is_file() and dst.stat().st_size > 32
    except Exception:
        return False


def generate_settings_1x_icons(rootfs: pathlib.Path) -> None:
    has_sips = shutil.which("sips") is not None
    has_xcrun = shutil.which("xcrun") is not None
    print(f"==> [SettingsIcons] Generating @1x icons for Settings & PreferenceBundles (sips={has_sips}, xcrun={has_xcrun})")

    total_created = 0
    total_existing = 0
    total_failed = 0
    car_files = []

    with tempfile.TemporaryDirectory(prefix="lite_1x_icons_") as td:
        tmp_dir = pathlib.Path(td)
        for rel in TARGET_SUBDIRS:
            base = rootfs / rel
            if not base.is_dir():
                continue

            dir_created = 0
            dir_found = 0
            for p in sorted(base.rglob("*")):
                if not p.is_file():
                    continue
                if p.suffix.lower() == ".car":
                    car_files.append(str(p.relative_to(rootfs)))
                    continue
                if "@2x" not in p.name or p.suffix.lower() != ".png":
                    continue

                dir_found += 1
                targets = derive_1x_targets(p)
                first_generated = None
                for t in targets:
                    if t.exists():
                        total_existing += 1
                        continue
                    if first_generated is not None and first_generated.is_file():
                        shutil.copyfile(first_generated, t)
                        os.chmod(t, 0o644)
                        dir_created += 1
                        total_created += 1
                        continue
                    if downsample_png(p, t, tmp_dir, has_sips, has_xcrun):
                        os.chmod(t, 0o644)
                        first_generated = t
                        dir_created += 1
                        total_created += 1
                    else:
                        total_failed += 1

            print(f"  - {rel}: scanned {dir_found} @2x PNGs -> created {dir_created} @1x PNGs")

    if car_files:
        print(f"  - [SettingsIcons] Detected .car asset catalogs ({len(car_files)}): {car_files[:12]}")
    print(
        f"  -> [SettingsIcons] Total: created={total_created}, already_existed={total_existing}, failed={total_failed}"
    )
    probe_settings_icon_sources(rootfs, car_files)



def probe_settings_icon_sources(rootfs: pathlib.Path, car_files: list[str]) -> None:
    """Inspect Preferences.app/Settings*.plist icon/iconCache keys and .car / .artwork catalogs."""
    import plistlib
    print("==> [SettingsProbe] Inspecting Settings*.plist icon definitions & .car/.artwork assets")
    pref_app = rootfs / "Applications/Preferences.app"
    for pname in ("Settings-iPhone.plist", "Settings.plist"):
        p = pref_app / pname
        if not p.is_file():
            continue
        try:
            doc = plistlib.loads(p.read_bytes())
        except Exception as exc:
            print(f"  [SettingsProbe] Failed parsing {pname}: {exc}")
            continue
        items = doc.get("items", []) if isinstance(doc, dict) else []
        print(f"  [SettingsProbe] {pname} ({len(items)} items, first 24 non-group rows):")
        shown = 0
        for it in items:
            if not isinstance(it, dict) or it.get("cell") == "PSGroupCell":
                continue
            brief = {
                k: it[k]
                for k in ("id", "label", "icon", "iconCache", "bundle", "appIDForLazyIcon", "cell")
                if k in it
            }
            print(f"    {brief!r}")
            shown += 1
            if shown >= 24:
                break

    # List .artwork files across Preferences directories
    artworks = []
    for rel in TARGET_SUBDIRS:
        base = rootfs / rel
        if not base.is_dir():
            continue
        for p in sorted(base.rglob("*.artwork")):
            if p.is_file():
                artworks.append(f"{p.relative_to(rootfs)} ({p.stat().st_size} bytes)")
    print(f"  [SettingsProbe] .artwork files ({len(artworks)}): {artworks[:16]}")

    # Inspect .car asset catalogs with macOS assetutil if present
    has_assetutil = shutil.which("assetutil") is not None
    if car_files and has_assetutil:
        for rel_car in car_files[:4]:
            car_path = rootfs / rel_car
            try:
                out = subprocess.check_output(
                    ["assetutil", "--info", str(car_path)],
                    text=True,
                    errors="replace",
                    timeout=20,
                )
                import json
                entries = json.loads(out)
                if isinstance(entries, list):
                    renditions = [e for e in entries if isinstance(e, dict) and "Name" in e]
                    scales = sorted({e.get("Scale") for e in renditions if "Scale" in e})
                    names = sorted({str(e.get("Name")) for e in renditions})
                    print(
                        f"  [SettingsProbe] {rel_car}: {len(renditions)} renditions, "
                        f"scales={scales}, sample names={names[:25]}"
                    )
            except Exception as exc:
                print(f"  [SettingsProbe] assetutil --info {rel_car} failed: {exc}")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("rootfs", type=pathlib.Path)
    args = ap.parse_args()
    generate_settings_1x_icons(args.rootfs)


if __name__ == "__main__":
    main()
