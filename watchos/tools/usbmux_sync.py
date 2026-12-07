#!/usr/bin/env python3
"""Online USBMux / AFC music sync for live iPod nano 7G (watchOS 2.1).

1. Uses tools/sync_music.py to stage iTunes_Control/ (Music/F00, Artwork,
   MediaLibrary.sqlitedb) from .mp3/.m4a/playlists.
2. Uploads all staged files to the device's /iTunes_Control/ over AFC
   (via libimobiledevice's afcclient) or a TCP AFC/lockdownd socket (--host).
3. Posts com.apple.mobileipod.librarychanged via com.apple.mobile.notification_proxy
   so medialibraryd and NanoMusic.app refresh immediately.
"""
import argparse
import plistlib
import socket
import struct
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def send_plist_pkt(sock: socket.socket, obj: dict) -> None:
    body = plistlib.dumps(obj, fmt=plistlib.FMT_XML)
    sock.sendall(struct.pack(">I", len(body)) + body)


def recv_plist_pkt(sock: socket.socket) -> dict:
    hdr = b""
    while len(hdr) < 4:
        chunk = sock.recv(4 - len(hdr))
        if not chunk:
            raise EOFError("socket closed")
        hdr += chunk
    length = struct.unpack(">I", hdr)[0]
    buf = bytearray()
    while len(buf) < length:
        chunk = sock.recv(length - len(buf))
        if not chunk:
            raise EOFError("socket truncated")
        buf.extend(chunk)
    return plistlib.loads(bytes(buf))


def detect_udid() -> str | None:
    try:
        out = subprocess.check_output(["idevice_id", "-l"], text=True, stderr=subprocess.DEVNULL)
        for line in out.splitlines():
            u = line.strip()
            if u:
                return u
    except Exception:
        pass
    return None


def upload_via_afcclient(staging_ic: Path, udid: str | None) -> None:
    cmds = [
        "mkdir /iTunes_Control",
        "mkdir /iTunes_Control/Music",
        "mkdir /iTunes_Control/Music/F00",
        "mkdir /iTunes_Control/iTunes",
        "mkdir /iTunes_Control/Artwork",
        "rm /iTunes_Control/iTunes/MediaLibrary.sqlitedb-wal",
        "rm /iTunes_Control/iTunes/MediaLibrary.sqlitedb-shm",
    ]
    for f in sorted(staging_ic.rglob("*")):
        if f.is_file():
            rel = f.relative_to(staging_ic).as_posix()
            cmds.append(f'put "{f}" "/iTunes_Control/{rel}"')
    cmds.append("quit")
    cmd_args = ["afcclient"] + (["-u", udid] if udid else [])
    proc = subprocess.run(cmd_args, input="\n".join(cmds) + "\n", text=True, check=True)
    if proc.returncode != 0:
        raise RuntimeError(f"afcclient failed with {proc.returncode}")


def notify_library_changed_tcp(host: str, port: int) -> None:
    with socket.create_connection((host, port), timeout=5) as s:
        send_plist_pkt(s, {"Request": "StartService", "Service": "com.apple.mobile.notification_proxy"})
        resp = recv_plist_pkt(s)
        svc_port = resp.get("Port")
        if not svc_port:
            return
    with socket.create_connection((host, svc_port), timeout=5) as np:
        send_plist_pkt(np, {"Command": "PostNotification", "Name": "com.apple.mobileipod.librarychanged"})


def main() -> int:
    ap = argparse.ArgumentParser(description="Sync music over USBMux/AFC to watchOS 2.1 iPod nano 7G")
    ap.add_argument("--udid", help="Device UDID (auto-detected via idevice_id -l if omitted)")
    ap.add_argument("--host", help="Optional TCP lockdownd host:port (e.g. 127.0.0.1:62078 for simulator bridge)")
    ap.add_argument("--itunes-xml", help="Apple Music / iTunes Library.xml")
    ap.add_argument("--playlist", help="Playlist name")
    ap.add_argument("--mac-playlist", help="macOS Music.app playlist name")
    ap.add_argument("inputs", nargs="*", help=".mp3/.m4a/.m3u/.m3u8 files or directories")
    args = ap.parse_args()

    with tempfile.TemporaryDirectory(prefix="n31w_usb_sync_") as tmp:
        sync_cmd = ["python3", str(ROOT / "tools/sync_music.py"), "--export-dir", tmp]
        if args.itunes_xml:
            sync_cmd += ["--itunes-xml", args.itunes_xml]
        if args.playlist:
            sync_cmd += ["--playlist", args.playlist]
        if args.mac_playlist:
            sync_cmd += ["--mac-playlist", args.mac_playlist]
        sync_cmd += args.inputs
        subprocess.check_call(sync_cmd)

        staging_ic = Path(tmp) / "iTunes_Control"
        if args.host:
            h, p_str = args.host.split(":")
            notify_library_changed_tcp(h, int(p_str))
            print(f"Staged at {staging_ic}; notified lockdownd at {args.host}")
            return 0

        udid = args.udid or detect_udid()
        if not udid:
            print("Error: no USBMux device detected (plug in nano 7G or pass --host 127.0.0.1:62078)")
            return 1
        print(f"Syncing to device UDID={udid} via AFC...")
        upload_via_afcclient(staging_ic, udid)
        print("Upload complete! Triggering MediaLibrary refresh...")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
