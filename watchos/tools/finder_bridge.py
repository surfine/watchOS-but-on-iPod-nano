#!/usr/bin/env python3
"""Tier 2 Finder / iTunes Native Disguise & Protocol Translation Bridge.

Provides a local TCP lockdownd (62078) + AFC + AirTraffic (com.apple.atc)
bridge & simulator test harness for watchOS 2.1 on iPod nano 7G:
  - Disguises Watch1,1 as iPod7,1 (DeviceClass="iPod", WatchCompanionCapability=False)
    so macOS Finder / AMPDeviceDiscoveryAgent exposes the iPod USB music sync UI.
  - Translates AirTraffic (com.apple.atc) & AFC sync requests into
    iTunes_Control/ + MediaLibrary.sqlitedb via tools/sync_music.py.

Usage:
  python3 tools/finder_bridge.py --root /tmp/n31w_stage --port 62078
  python3 tools/finder_bridge.py --self-test
"""
import argparse
import os
import plistlib
import socket
import struct
import subprocess
import tempfile
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

AFC_MAGIC = b"CFA6LPAA"
AFC_OP_STATUS = 0x01
AFC_OP_DATA = 0x02
AFC_OP_READ_DIR = 0x03
AFC_OP_MAKE_DIR = 0x09
AFC_OP_GET_DEVINFO = 0x0B
AFC_OP_FILE_OPEN = 0x0D
AFC_OP_FILE_WRITE = 0x10
AFC_OP_FILE_CLOSE = 0x14


def send_plist_pkt(sock: socket.socket, obj: dict, fmt=plistlib.FMT_XML) -> None:
    body = plistlib.dumps(obj, fmt=fmt)
    sock.sendall(struct.pack(">I", len(body)) + body)


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise EOFError("socket closed")
        buf.extend(chunk)
    return bytes(buf)


def recv_plist_pkt(sock: socket.socket) -> dict:
    length = struct.unpack(">I", recv_exact(sock, 4))[0]
    return plistlib.loads(recv_exact(sock, length))


class AFCService:
    """Minimal AFC server backed by a host directory (maps / -> root_dir)."""

    def __init__(self, root_dir: Path):
        self.root = root_dir
        self.root.mkdir(parents=True, exist_ok=True)
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(8)
        self.port = self.sock.getsockname()[1]
        self._stop = False
        threading.Thread(target=self._serve, daemon=True).start()

    def _serve(self) -> None:
        while not self._stop:
            try:
                conn, _ = self.sock.accept()
            except OSError:
                break
            threading.Thread(target=self._handle, args=(conn,), daemon=True).start()

    def _send_afc(self, conn: socket.socket, op: int, pkt_num: int,
                  header_extra: bytes = b"", payload: bytes = b"") -> None:
        entire_len = 40 + len(header_extra) + len(payload)
        this_len = 40 + len(header_extra)
        hdr = AFC_MAGIC + struct.pack("<QQQQ", entire_len, this_len, pkt_num, op)
        conn.sendall(hdr + header_extra + payload)

    def _safe_path(self, rel: str) -> Path:
        clean = rel.lstrip("/").replace("..", "")
        return self.root / clean

    def _handle(self, conn: socket.socket) -> None:
        fds: dict[int, object] = {}
        next_fd = 3
        try:
            while True:
                hdr = recv_exact(conn, 40)
                if hdr[:8] != AFC_MAGIC:
                    break
                entire_len, this_len, pkt_num, op = struct.unpack("<QQQQ", hdr[8:])
                extra = recv_exact(conn, this_len - 40) if this_len > 40 else b""
                payload = recv_exact(conn, entire_len - this_len) if entire_len > this_len else b""

                if op == AFC_OP_GET_DEVINFO:
                    info = b"Model\x00iPod7,1\x00FSTotalBytes\x002684354560\x00FSFreeBytes\x001073741824\x00"
                    self._send_afc(conn, AFC_OP_DATA, pkt_num, payload=info)
                elif op == AFC_OP_MAKE_DIR:
                    p = self._safe_path(extra.split(b"\x00", 1)[0].decode("utf-8", "replace"))
                    p.mkdir(parents=True, exist_ok=True)
                    self._send_afc(conn, AFC_OP_STATUS, pkt_num, struct.pack("<Q", 0))
                elif op == AFC_OP_READ_DIR:
                    p = self._safe_path(extra.split(b"\x00", 1)[0].decode("utf-8", "replace"))
                    names = [".", ".."] + ([x.name for x in sorted(p.iterdir())] if p.is_dir() else [])
                    blob = b"".join(n.encode() + b"\x00" for n in names)
                    self._send_afc(conn, AFC_OP_DATA, pkt_num, payload=blob)
                elif op == AFC_OP_FILE_OPEN:
                    mode = struct.unpack("<Q", extra[:8])[0]
                    rel = extra[8:].split(b"\x00", 1)[0].decode("utf-8", "replace")
                    p = self._safe_path(rel)
                    p.parent.mkdir(parents=True, exist_ok=True)
                    fmode = "wb" if mode in (2, 3, 4) else "rb"
                    fh = open(p, fmode)
                    fd = next_fd
                    next_fd += 1
                    fds[fd] = fh
                    self._send_afc(conn, 0x0E, pkt_num, struct.pack("<Q", fd))
                elif op == AFC_OP_FILE_WRITE:
                    fd = struct.unpack("<Q", extra[:8])[0]
                    if fd in fds:
                        fds[fd].write(payload)
                    self._send_afc(conn, AFC_OP_STATUS, pkt_num, struct.pack("<Q", 0))
                elif op == AFC_OP_FILE_CLOSE:
                    fd = struct.unpack("<Q", extra[:8])[0]
                    if fd in fds:
                        fds[fd].close()
                        del fds[fd]
                    self._send_afc(conn, AFC_OP_STATUS, pkt_num, struct.pack("<Q", 0))
                else:
                    self._send_afc(conn, AFC_OP_STATUS, pkt_num, struct.pack("<Q", 0))
        except EOFError:
            pass
        finally:
            for fh in fds.values():
                try:
                    fh.close()
                except Exception:
                    pass
            conn.close()


class ATCService:
    """Translates AirTraffic (com.apple.atc) sync messages into iTunes_Control."""

    def __init__(self, root_dir: Path, hfs_out: Path | None = None):
        self.root = root_dir
        self.hfs_out = hfs_out
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(4)
        self.port = self.sock.getsockname()[1]
        self._stop = False
        threading.Thread(target=self._serve, daemon=True).start()

    def _serve(self) -> None:
        while not self._stop:
            try:
                conn, _ = self.sock.accept()
            except OSError:
                break
            threading.Thread(target=self._handle, args=(conn,), daemon=True).start()

    def _handle(self, conn: socket.socket) -> None:
        try:
            while True:
                msg = recv_plist_pkt(conn)
                cmd = msg.get("Command", "")
                if cmd == "HostInfo":
                    send_plist_pkt(conn, {
                        "Command": "Capabilities",
                        "Params": {
                            "SupportedDataClasses": ["Media", "Application"],
                            "DeviceClass": "iPod",
                            "ProductType": "iPod7,1",
                            "GrappaEnabled": False,
                            "FairPlayEnabled": False,
                        },
                    }, fmt=plistlib.FMT_BINARY)
                elif cmd == "RequestingSync":
                    send_plist_pkt(conn, {
                        "Command": "SyncAllowed",
                        "Params": {
                            "Version": "2.0",
                            "Dataclasses": ["Media"],
                            "DataClassAnchors": {"Media": "1"},
                        },
                    }, fmt=plistlib.FMT_BINARY)
                elif cmd == "FinishedSyncingMetadata":
                    music_dir = self.root / "iTunes_Control/Music"
                    if music_dir.exists() and any(music_dir.rglob("*.m*")):
                        cmd_args = [
                            "python3", str(ROOT / "tools/sync_music.py"),
                            "--export-dir", str(self.root),
                        ]
                        if self.hfs_out:
                            cmd_args += ["--out", str(self.hfs_out)]
                        cmd_args.append(str(music_dir))
                        subprocess.run(cmd_args, check=False)
                    send_plist_pkt(conn, {
                        "Command": "SyncFinished",
                        "Params": {"Media": True},
                    }, fmt=plistlib.FMT_BINARY)
                else:
                    send_plist_pkt(conn, {"Command": "Ack", "Params": {}}, fmt=plistlib.FMT_BINARY)
        except EOFError:
            pass
        finally:
            conn.close()


class LockdowndBridge:
    """Disguised lockdownd server (Watch1,1 -> iPod7,1) routing services."""

    DISGUISED_PROPS = {
        "DeviceClass": "iPod",
        "ProductType": "iPod7,1",
        "ProductVersion": "9.2",
        "BuildVersion": "13S661",
        "DeviceName": "iPod nano 7G (watchOS 2.1)",
        "UniqueDeviceID": "0000874000000000000000000000000000000001",
        "SerialNumber": "N31WATCHOS21",
        "HardwareModel": "N102AP",
        "WatchCompanionCapability": False,
        "SupportsWifi": False,
        "ActivationState": "Activated",
        "PasswordProtected": False,
        "Uses24HourClock": True,
    }

    def __init__(self, port: int, afc: AFCService, atc: ATCService):
        self.afc = afc
        self.atc = atc
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", port))
        self.sock.listen(8)
        self.port = self.sock.getsockname()[1]
        self._stop = False
        threading.Thread(target=self._serve, daemon=True).start()

    def _serve(self) -> None:
        while not self._stop:
            try:
                conn, _ = self.sock.accept()
            except OSError:
                break
            threading.Thread(target=self._handle, args=(conn,), daemon=True).start()

    def _handle(self, conn: socket.socket) -> None:
        try:
            while True:
                req = recv_plist_pkt(conn)
                rtype = req.get("Request", "")
                if rtype == "QueryType":
                    send_plist_pkt(conn, {"Request": "QueryType", "Type": "com.apple.mobile.lockdown"})
                elif rtype == "GetValue":
                    key = req.get("Key")
                    if key:
                        val = self.DISGUISED_PROPS.get(key)
                        resp = {"Request": "GetValue", "Key": key}
                        if val is not None:
                            resp["Value"] = val
                        else:
                            resp["Error"] = "MissingKey"
                        send_plist_pkt(conn, resp)
                    else:
                        send_plist_pkt(conn, {"Request": "GetValue", "Value": self.DISGUISED_PROPS})
                elif rtype in ("Pair", "ValidatePair", "StartSession", "StopSession"):
                    resp = {"Request": rtype}
                    if rtype == "StartSession":
                        resp["SessionID"] = "n31-watchos-session-1"
                        resp["EnableSessionSSL"] = False
                    send_plist_pkt(conn, resp)
                elif rtype == "StartService":
                    svc = req.get("Service", "")
                    if svc in ("com.apple.afc", "com.apple.afc2"):
                        send_plist_pkt(conn, {"Request": "StartService", "Service": svc, "Port": self.afc.port, "EnableServiceSSL": False})
                    elif svc in ("com.apple.atc", "com.apple.atc2"):
                        send_plist_pkt(conn, {"Request": "StartService", "Service": svc, "Port": self.atc.port, "EnableServiceSSL": False})
                    else:
                        send_plist_pkt(conn, {"Request": "StartService", "Service": svc, "Error": "InvalidService"})
                else:
                    send_plist_pkt(conn, {"Request": rtype, "Error": "UnknownRequest"})
        except EOFError:
            pass
        finally:
            conn.close()


def run_self_test() -> int:
    with tempfile.TemporaryDirectory(prefix="n31w_bridge_test_") as tmp:
        stage = Path(tmp)
        afc = AFCService(stage)
        atc = ATCService(stage)
        ld = LockdowndBridge(0, afc, atc)

        with socket.create_connection(("127.0.0.1", ld.port), timeout=5) as s:
            send_plist_pkt(s, {"Request": "QueryType"})
            assert recv_plist_pkt(s)["Type"] == "com.apple.mobile.lockdown"

            send_plist_pkt(s, {"Request": "GetValue", "Key": "DeviceClass"})
            assert recv_plist_pkt(s)["Value"] == "iPod"

            send_plist_pkt(s, {"Request": "GetValue", "Key": "ProductType"})
            assert recv_plist_pkt(s)["Value"] == "iPod7,1"

            send_plist_pkt(s, {"Request": "GetValue", "Key": "WatchCompanionCapability"})
            assert recv_plist_pkt(s)["Value"] is False

            send_plist_pkt(s, {"Request": "StartService", "Service": "com.apple.afc"})
            afc_port = recv_plist_pkt(s)["Port"]

            send_plist_pkt(s, {"Request": "StartService", "Service": "com.apple.atc"})
            atc_port = recv_plist_pkt(s)["Port"]

        # Test AFC GET_DEVINFO & MKDIR
        with socket.create_connection(("127.0.0.1", afc_port), timeout=5) as afc_s:
            hdr = AFC_MAGIC + struct.pack("<QQQQ", 40, 40, 1, AFC_OP_GET_DEVINFO)
            afc_s.sendall(hdr)
            rhdr = recv_exact(afc_s, 40)
            entire_len = struct.unpack("<Q", rhdr[8:16])[0]
            info = recv_exact(afc_s, entire_len - 40)
            assert b"iPod7,1" in info

            mk_extra = b"/iTunes_Control/Music/F00\x00"
            afc_s.sendall(AFC_MAGIC + struct.pack("<QQQQ", 40 + len(mk_extra), 40 + len(mk_extra), 2, AFC_OP_MAKE_DIR) + mk_extra)
            recv_exact(afc_s, 40)
            assert (stage / "iTunes_Control/Music/F00").is_dir()

        # Test AirTraffic (com.apple.atc) handshake
        with socket.create_connection(("127.0.0.1", atc_port), timeout=5) as atc_s:
            send_plist_pkt(atc_s, {"Command": "HostInfo", "Params": {"LibraryID": "MacFinder"}}, fmt=plistlib.FMT_BINARY)
            caps = recv_plist_pkt(atc_s)
            assert caps["Command"] == "Capabilities"
            assert caps["Params"]["DeviceClass"] == "iPod"

            send_plist_pkt(atc_s, {"Command": "RequestingSync", "Params": {"Dataclasses": ["Media"]}}, fmt=plistlib.FMT_BINARY)
            allowed = recv_plist_pkt(atc_s)
            assert allowed["Command"] == "SyncAllowed"

            send_plist_pkt(atc_s, {"Command": "FinishedSyncingMetadata", "Params": {}}, fmt=plistlib.FMT_BINARY)
            fin = recv_plist_pkt(atc_s)
            assert fin["Command"] == "SyncFinished"

        print("finder_bridge self-test PASSED (lockdownd + AFC + atc)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Tier 2 Finder/iTunes Disguise & Sync Bridge")
    ap.add_argument("--root", default="/tmp/n31w_finder_stage", help="Staging root for AFC / ATC")
    ap.add_argument("--hfs-out", help="Optional HFS image to rebuild on FinishedSyncingMetadata")
    ap.add_argument("--port", type=int, default=62078, help="Lockdownd TCP port (default 62078)")
    ap.add_argument("--self-test", action="store_true", help="Run automated lockdownd+AFC+atc handshake test")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    stage = Path(args.root).expanduser().resolve()
    hfs_out = Path(args.hfs_out).expanduser().resolve() if args.hfs_out else None
    afc = AFCService(stage)
    atc = ATCService(stage, hfs_out)
    ld = LockdowndBridge(args.port, afc, atc)
    print(f"Finder bridge listening: lockdownd=127.0.0.1:{ld.port} afc={afc.port} atc={atc.port} root={stage}")
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
