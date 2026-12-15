#!/usr/bin/env python3
"""Offline & Staging Music Sync for watchOS 2.1 on iPod nano 7G (NanoEmu / N31).

Supports:
  - .mp3 / .m4a files and directories
  - .m3u / .m3u8 playlists
  - Apple Music / iTunes Library.xml (--itunes-xml + --playlist)
  - Direct macOS Music.app playlist export (--mac-playlist)
  - Embedded cover artwork extraction -> iTunes_Control/Artwork/
  - Output to either a fresh CoW HFS+ image (--out) or a staging directory (--export-dir)
    for USBMux / AFC upload.
"""
import argparse
import hashlib
import os
import plistlib
import re
import shutil
import sqlite3
import struct
import subprocess
import tempfile
import time
import urllib.parse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]   # tools -> watchos -> src -> repo root (w2/, run/)
DEFAULT_BASE = ROOT / "w2" / "wos2.1-ca-npd.hfs"
CSSTORE = ROOT / "w2" / "LaunchServices-134.csstore"
LIBN31UI = ROOT / "run" / "re" / "libn31ui_w2.dylib"
LIBN31SYNC = ROOT / "run" / "re" / "libn31sync.dylib"
DAEMONS_DIR = ROOT / "w2" / "daemons"
DB_TEMPLATE = ROOT / "w2" / "MediaLibrary.sqlitedb.template"


def probe_audio(path: Path) -> dict:
    """Extract duration_ms, sample_rate, bit_rate, and tags via afinfo/ffprobe."""
    info = {
        "title": path.stem,
        "artist": "Unknown Artist",
        "album": "Unknown Album",
        "duration_ms": 180000.0,
        "sample_rate": 44100.0,
        "bit_rate": 128000,
        "format": path.suffix.lstrip(".").lower(),
    }
    try:
        out = subprocess.check_output(["afinfo", str(path)], text=True, stderr=subprocess.STDOUT)
        m_dur = re.search(r"estimated duration:\s+([\d.]+)\s+sec", out)
        if m_dur:
            info["duration_ms"] = float(m_dur.group(1)) * 1000.0
        m_sr = re.search(r"([\d.]+)\s+Hz", out)
        if m_sr:
            info["sample_rate"] = float(m_sr.group(1))
        m_br = re.search(r"bit rate:\s+(\d+)\s+bits per second", out)
        if m_br:
            info["bit_rate"] = int(m_br.group(1))
    except Exception:
        pass
    try:
        out = subprocess.check_output(
            ["ffprobe", "-v", "quiet", "-show_entries",
             "format_tags=title,artist,album:format=duration,bit_rate",
             "-of", "default=noprint_wrappers=1", str(path)],
            text=True, stderr=subprocess.DEVNULL,
        )
        for line in out.splitlines():
            if "=" not in line:
                continue
            k, v = line.split("=", 1)
            k, v = k.strip().lower(), v.strip()
            if not v:
                continue
            if k == "tag:title":
                info["title"] = v
            elif k == "tag:artist":
                info["artist"] = v
            elif k == "tag:album":
                info["album"] = v
            elif k == "duration":
                info["duration_ms"] = float(v) * 1000.0
            elif k == "bit_rate":
                info["bit_rate"] = int(v)
    except Exception:
        pass
    return info


def extract_artwork(track_path: Path, artwork_dir: Path) -> str | None:
    """Extract embedded cover art to JPEG; return relative token/filename or None."""
    artwork_dir.mkdir(parents=True, exist_ok=True)
    tmp_jpg = artwork_dir / f".tmp_{os.getpid()}.jpg"
    try:
        res = subprocess.run(
            ["ffmpeg", "-y", "-v", "quiet", "-i", str(track_path),
             "-an", "-vcodec", "mjpeg", "-frames:v", "1", str(tmp_jpg)],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        if res.returncode == 0 and tmp_jpg.exists() and tmp_jpg.stat().st_size > 128:
            data = tmp_jpg.read_bytes()
            token = hashlib.sha1(data).hexdigest()[:16]
            dst = artwork_dir / f"{token}.jpg"
            if not dst.exists():
                dst.write_bytes(data)
                os.chmod(dst, 0o644)
            tmp_jpg.unlink(missing_ok=True)
            return token
    except Exception:
        pass
    tmp_jpg.unlink(missing_ok=True)
    return None


def parse_m3u(m3u_path: Path) -> tuple[str, list[Path]]:
    tracks = []
    base = m3u_path.parent
    for raw in m3u_path.read_text("utf-8", errors="replace").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        p = Path(urllib.parse.unquote(line[7:])) if line.startswith("file://") else Path(line)
        if not p.is_absolute():
            p = (base / p).resolve()
        if p.is_file() and p.suffix.lower() in {".mp3", ".m4a"}:
            tracks.append(p)
    return m3u_path.stem, tracks


def parse_itunes_xml(xml_path: Path, playlist_name: str | None) -> dict[str, list[Path]]:
    with open(xml_path, "rb") as f:
        lib = plistlib.load(f)
    track_map = {}
    for tid, info in lib.get("Tracks", {}).items():
        loc = info.get("Location")
        if not loc or not loc.startswith("file://"):
            continue
        p = Path(urllib.parse.unquote(urllib.parse.urlparse(loc).path))
        if p.is_file() and p.suffix.lower() in {".mp3", ".m4a"}:
            track_map[str(tid)] = p

    playlists: dict[str, list[Path]] = {}
    for pl in lib.get("Playlists", []):
        name = pl.get("Name", "Playlist")
        if playlist_name and name != playlist_name:
            continue
        if pl.get("Master"):
            continue
        items = []
        for entry in pl.get("Playlist Items", []):
            p = track_map.get(str(entry.get("Track ID")))
            if p:
                items.append(p)
        if items:
            playlists[name] = items
    if not playlists and not playlist_name and track_map:
        playlists["Synced Music"] = list(track_map.values())
    return playlists


def query_mac_music_playlist(playlist_name: str) -> list[Path]:
    script = f'''
    tell application "Music"
        set outPaths to {{}}
        repeat with t in (tracks of playlist "{playlist_name}")
            try
                set loc to location of t
                if loc is not missing value then
                    set end of outPaths to POSIX path of loc
                end if
            end try
        end repeat
        return outPaths
    end tell
    '''
    out = subprocess.check_output(["osascript", "-e", script], text=True)
    tracks = []
    for item in out.strip().split(", "):
        p = Path(item.strip())
        if p.is_file() and p.suffix.lower() in {".mp3", ".m4a"}:
            tracks.append(p)
    return tracks


def collect_inputs(inputs: list[str], itunes_xml: str | None,
                   playlist_name: str | None, mac_playlist: str | None) -> dict[str, list[Path]]:
    playlists: dict[str, list[Path]] = {}
    if itunes_xml:
        playlists.update(parse_itunes_xml(Path(itunes_xml).expanduser().resolve(), playlist_name))
    if mac_playlist:
        pl_tracks = query_mac_music_playlist(mac_playlist)
        if pl_tracks:
            playlists[mac_playlist] = pl_tracks
    loose: list[Path] = []
    for raw in inputs:
        p = Path(raw).expanduser().resolve()
        if p.is_file() and p.suffix.lower() in {".m3u", ".m3u8"}:
            name, m_tracks = parse_m3u(p)
            if m_tracks:
                playlists[name] = m_tracks
        elif p.is_dir():
            for child in sorted(p.rglob("*")):
                if child.is_file() and child.suffix.lower() in {".mp3", ".m4a"}:
                    loose.append(child)
        elif p.is_file() and p.suffix.lower() in {".mp3", ".m4a"}:
            loose.append(p)
    if loose:
        playlists[playlist_name or "Synced Music"] = loose
    return playlists


def build_db(db_path: Path, track_records: list[dict], playlists: dict[str, list[int]]) -> None:
    shutil.copyfile(DB_TEMPLATE, db_path)
    conn = sqlite3.connect(str(db_path))
    cur = conn.cursor()

    now = int(time.time()) - 978307200
    cur.execute("INSERT OR IGNORE INTO base_location (base_location_id, path) VALUES (1, 'iTunes_Control/Music')")

    artists, albums = {}, {}
    next_artist_pid, next_album_pid = 101, 201
    cur.execute("INSERT OR IGNORE INTO composer (composer_pid, composer) VALUES (1, '')")
    cur.execute("INSERT OR IGNORE INTO genre (genre_id, genre) VALUES (1, 'Music')")

    for idx, tr in enumerate(track_records, start=1):
        item_pid = tr["item_pid"]
        artist = tr["artist"]
        if artist not in artists:
            apid = next_artist_pid
            next_artist_pid += 1
            artists[artist] = apid
            cur.execute(
                "INSERT OR REPLACE INTO item_artist (item_artist_pid, item_artist, sort_item_artist, representative_item_pid, keep_local, keep_local_status) "
                "VALUES (?, ?, ?, ?, 1, 1)", (apid, artist, artist, item_pid),
            )
            cur.execute(
                "INSERT OR REPLACE INTO album_artist (album_artist_pid, album_artist, sort_album_artist, representative_item_pid, keep_local, keep_local_status) "
                "VALUES (?, ?, ?, ?, 1, 1)", (apid, artist, artist, item_pid),
            )
        apid = artists[artist]

        album_key = (tr["album"], apid)
        if album_key not in albums:
            alpid = next_album_pid
            next_album_pid += 1
            albums[album_key] = (alpid, tr.get("artwork_token"))
            cur.execute(
                "INSERT OR REPLACE INTO album (album_pid, album, sort_album, album_artist_pid, representative_item_pid, keep_local, keep_local_status) "
                "VALUES (?, ?, ?, ?, ?, 1, 1)", (alpid, tr["album"], tr["album"], apid, item_pid),
            )
        alpid, _ = albums[album_key]

        order = idx * 100
        cur.execute(
            "INSERT INTO item (item_pid, media_type, title_order, item_artist_pid, item_artist_order, "
            "album_pid, album_order, album_artist_pid, album_artist_order, composer_pid, composer_order, "
            "genre_id, genre_order, disc_number, track_number, base_location_id, remote_location_id, "
            "keep_local, keep_local_status, in_my_library, date_added) "
            "VALUES (?, 8, ?, ?, ?, ?, ?, ?, ?, 1, 100, 1, 100, 1, ?, 1, 0, 1, 1, 1, ?)",
            (item_pid, order, apid, order, alpid, order, apid, order, idx, now),
        )
        cur.execute(
            "INSERT INTO item_extra (item_pid, title, sort_title, disc_count, track_count, total_time_ms, "
            "location, file_size, date_modified, media_kind, location_kind_id) "
            "VALUES (?, ?, ?, 1, ?, ?, ?, ?, ?, 1, 1)",
            (item_pid, tr["title"], tr["title"], len(track_records), tr["duration_ms"],
             tr["rel_path"], tr["file_size"], now),
        )
        codec_type = 0x6D703320 if tr["format"] == "mp3" else 0x6D703461
        cur.execute(
            "INSERT INTO item_playback (item_pid, audio_format, bit_rate, codec_type, data_kind, "
            "duration, format, sample_rate, start_time_ms, stop_time_ms) "
            "VALUES (?, 1, ?, ?, 0, ?, ?, ?, 0.0, ?)",
            (item_pid, tr["bit_rate"], codec_type, int(tr["duration_ms"]),
             tr["format"], tr["sample_rate"], tr["duration_ms"]),
        )
        cur.execute("INSERT INTO item_stats (item_pid, hidden) VALUES (?, 0)", (item_pid,))
        cur.execute("INSERT INTO item_store (item_pid, sync_id) VALUES (?, ?)", (item_pid, item_pid))
        cur.execute("UPDATE item SET in_my_library = 1, remote_location_id = 0 WHERE item_pid = ?", (item_pid,))

        tok = tr.get("artwork_token")
        if tok:
            cur.execute(
                "INSERT OR IGNORE INTO artwork (artwork_token, artwork_source_type, relative_path, artwork_type) "
                "VALUES (?, 100, ?, 1)", (tok, f"Artwork/{tok}.jpg"),
            )
            cur.execute(
                "INSERT OR IGNORE INTO artwork_token (artwork_token, artwork_source_type, artwork_type, entity_pid, entity_type) "
                "VALUES (?, 100, 1, ?, 0)", (tok, item_pid),
            )
            cur.execute(
                "INSERT OR IGNORE INTO best_artwork_token (entity_pid, entity_type, artwork_type, available_artwork_token, fetchable_artwork_token, fetchable_artwork_source_type) "
                "VALUES (?, 0, 1, ?, ?, 100)", (item_pid, tok, tok),
            )

    primary_pid = None
    for p_idx, (pl_name, pids) in enumerate(playlists.items(), start=1):
        pl_pid = 5000 + p_idx
        if primary_pid is None:
            primary_pid = pl_pid
        cur.execute(
            "INSERT OR REPLACE INTO container (container_pid, distinguished_kind, date_created, date_modified, "
            "name, name_order, is_owner, is_editable, contained_media_type, is_hidden, is_saveable, "
            "keep_local, keep_local_status) "
            "VALUES (?, 0, ?, ?, ?, ?, 1, 1, 8, 0, 1, 1, 1)",
            (pl_pid, now, now, pl_name, p_idx * 100),
        )
        pid_blob = b"".join(struct.pack("<q", pid) for pid in pids)
        cur.execute("INSERT OR REPLACE INTO container_items (container_pid, item_pid_data) VALUES (?, ?)", (pl_pid, pid_blob))
        cur.execute("INSERT OR REPLACE INTO container_item_media_type (container_pid, media_type, count) VALUES (?, 8, ?)", (pl_pid, len(pids)))

    if primary_pid is not None:
        cur.execute("UPDATE db_info SET primary_container_pid = ?", (primary_pid,))

    conn.commit()
    conn.close()


def populate_itunes_control(ic_root: Path, playlists_paths: dict[str, list[Path]]) -> int:
    music_f00 = ic_root / "Music/F00"
    itunes_dir = ic_root / "iTunes"
    artwork_dir = ic_root / "Artwork"
    music_f00.mkdir(parents=True, exist_ok=True)
    itunes_dir.mkdir(parents=True, exist_ok=True)

    path_to_pid: dict[Path, int] = {}
    records: list[dict] = []
    playlists_pids: dict[str, list[int]] = {}
    idx = 0

    for pl_name, plist in playlists_paths.items():
        pids = []
        for src in plist:
            if src not in path_to_pid:
                idx += 1
                item_pid = 1000 + idx
                path_to_pid[src] = item_pid
                ext = src.suffix.lower()
                fname = f"TRK{idx:03d}{ext}"
                dst = music_f00 / fname
                shutil.copyfile(src, dst)
                os.chmod(dst, 0o644)
                meta = probe_audio(src)
                meta["item_pid"] = item_pid
                meta["rel_path"] = f"F00/{fname}"
                meta["file_size"] = dst.stat().st_size
                meta["artwork_token"] = extract_artwork(src, artwork_dir)
                records.append(meta)
                print(f"  [{idx}] {src.name} -> {meta['rel_path']} ({meta['duration_ms']/1000:.1f}s)"
                      + (" [art]" if meta["artwork_token"] else ""))
            pids.append(path_to_pid[src])
        playlists_pids[pl_name] = pids

    db_dst = itunes_dir / "MediaLibrary.sqlitedb"
    for side in ("MediaLibrary.sqlitedb-shm", "MediaLibrary.sqlitedb-wal"):
        (itunes_dir / side).unlink(missing_ok=True)
    build_db(db_dst, records, playlists_pids)
    os.chmod(db_dst, 0o644)
    return len(records)


def install_daemons_and_libs(mnt: Path) -> None:
    # The bundled daemons, LaunchServices cache and shim are watchOS 2.1's (w2/).
    # On a watchOS 2.2.2 image (ProductBuildVersion 13V604) they overwrite its own
    # shim and daemons and the image no longer boots (12-15, release-test3/4).
    # Keep the image's files there.
    sv = mnt / "System/Library/CoreServices/SystemVersion.plist"
    try:
        build = plistlib.loads(sv.read_bytes()).get("ProductBuildVersion")
    except Exception:
        build = None
    if build == "13V604":
        print("  2.2.2 image: keeping its own shim and daemons")
        return
    cs_dst = mnt / "private/var/mobile/Library/Caches/com.apple.LaunchServices-134.csstore"
    cs_dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(CSSTORE, cs_dst)

    ui_dst = mnt / "usr/lib/libn31ui.dylib"
    shutil.copyfile(LIBN31UI, ui_dst)
    os.chmod(ui_dst, 0o755)

    if LIBN31SYNC.exists():
        sync_dst = mnt / "usr/lib/libn31sync.dylib"
        shutil.copyfile(LIBN31SYNC, sync_dst)
        os.chmod(sync_dst, 0o755)

    ld_dir = mnt / "System/Library/LaunchDaemons"
    for src_p in DAEMONS_DIR.glob("*.plist"):
        dst_p = ld_dir / src_p.name
        shutil.copyfile(src_p, dst_p)
        os.chmod(dst_p, 0o644)


def main() -> int:
    ap = argparse.ArgumentParser(description="Sync .mp3/.m4a/playlists into watchOS 2.1 iTunes_Control")
    ap.add_argument("--base", default=str(DEFAULT_BASE), help="Clean base HFS image")
    ap.add_argument("--out", help="Output HFS image (created via cp -c)")
    ap.add_argument("--export-dir", help="Export iTunes_Control/ into a local directory instead of HFS")
    ap.add_argument("--itunes-xml", help="Path to Apple Music / iTunes Library.xml")
    ap.add_argument("--playlist", help="Playlist name to filter from Library.xml or name for loose tracks")
    ap.add_argument("--mac-playlist", help="Read playlist directly from macOS Music.app")
    ap.add_argument("inputs", nargs="*", help=".mp3/.m4a/.m3u/.m3u8 files or directories")
    args = ap.parse_args()

    if not args.out and not args.export_dir:
        ap.error("Must specify either --out <image.hfs> or --export-dir <dir>")

    playlists = collect_inputs(args.inputs, args.itunes_xml, args.playlist, args.mac_playlist)
    if not playlists:
        print("Error: no .mp3 or .m4a tracks found")
        return 1

    if args.export_dir:
        ic_root = Path(args.export_dir).expanduser().resolve() / "iTunes_Control"
        n = populate_itunes_control(ic_root, playlists)
        print(f"Exported {n} track(s) across {len(playlists)} playlist(s) to {ic_root}")

    if args.out:
        base = Path(args.base).resolve()
        out = Path(args.out).resolve()
        if out.exists():
            out.unlink()
        subprocess.check_call(["cp", "-c", str(base), str(out)])
        mnt = Path(tempfile.mkdtemp(prefix="n31w_sync_"))
        try:
            subprocess.check_call([
                "hdiutil", "attach", "-nobrowse", "-noverify", "-noautoopen",
                "-imagekey", "diskimage-class=CRawDiskImage",
                "-mountpoint", str(mnt), str(out),
            ], stdout=subprocess.DEVNULL)
            install_daemons_and_libs(mnt)
            n = populate_itunes_control(mnt / "private/var/mobile/Media/iTunes_Control", playlists)
            print(f"Synced {n} track(s) across {len(playlists)} playlist(s) into {out}")
        finally:
            subprocess.run(["hdiutil", "detach", str(mnt)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            shutil.rmtree(mnt, ignore_errors=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
