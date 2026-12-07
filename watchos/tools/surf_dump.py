#!/usr/bin/env python3
"""surf_dump.py -- boot an image with QEMU's gdbstub and dump an IOSurface's
pixels straight out of guest memory (no kernel rebuild needed).

  python3 -I tools/surf_dump.py <tag> <bundle> <image> <t1[,t2,...]> [surface_id]

Needs a kernel bundle whose driver logs

    N31 LOOKUP id=<n> bytes=0x<kernelVA> len=<bytes>

which the FORCE bundles w2/xnu_ios_wos2_{hash,kports,ptrace}.bin print on every
blank SwapEnd.  The guest runs until each sample time, is then interrupted and
the surface is read through the gdbstub.

NOTE: this NanoEmu gdbstub only honours the 0x03 interrupt after the client
has resumed the guest with 'c'; connecting alone already leaves it stopped.

Writes run/logs/<tag>.surf<id>.<t>.png/.raw and prints a summary per sample.
"""
import hashlib
import os
import re
import socket
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
QEMU = os.environ.get(
    'NANOEMU_QEMU',
    '/tmp/n31w/src/third_party/NanoEmu/emulator/build/qemu-system-arm')
W, H = 240, 432


class RSP:
    def __init__(self, host, port):
        self.s = socket.create_connection((host, port), timeout=20)
        self.buf = b''

    def _byte(self):
        if not self.buf:
            self.buf = self.s.recv(65536)
            if not self.buf:
                raise EOFError('gdbstub closed')
        c, self.buf = self.buf[:1], self.buf[1:]
        return c

    def send(self, pkt):
        data = pkt.encode()
        self.s.sendall(b'$' + data + b'#%02x' % (sum(data) & 0xff))
        while self._byte() != b'+':
            pass

    def recv(self, timeout=15):
        self.s.settimeout(timeout)
        try:
            while self._byte() != b'$':
                pass
        finally:
            self.s.settimeout(None)
        d = b''
        while True:
            c = self._byte()
            if c == b'#':
                self._byte()
                self._byte()
                self.s.sendall(b'+')
                return d.decode()
            d += c

    def cmd(self, pkt, timeout=15):
        self.send(pkt)
        return self.recv(timeout)

    def halt(self):
        """resume, then interrupt: the only sequence this stub accepts."""
        self.send('c')
        time.sleep(0.3)
        self.s.sendall(b'\x03')
        return self.recv(timeout=20)

    def resume(self):
        self.send('c')

    def read_mem(self, addr, n, chunk=0x400):
        out = bytearray()
        while n > 0:
            k = min(chunk, n)
            r = self.cmd('m%x,%x' % (addr, k))
            if not r or r.startswith('E'):
                raise RuntimeError('read failed at 0x%x: %r' % (addr, r))
            b = bytes.fromhex(r)
            if len(b) != k:
                raise RuntimeError('short read at 0x%x: %d/%d' % (addr, len(b), k))
            out += b
            addr += k
            n -= k
        return bytes(out)


def write_png(path, w, h, bgra):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        row = bgra[y * w * 4:(y + 1) * w * 4]
        rgb = bytearray(w * 3)
        rgb[0::3] = row[2::4]
        rgb[1::3] = row[1::4]
        rgb[2::3] = row[0::4]
        raw += rgb

    def chunk(tag, data):
        c = struct.pack('>I', len(data)) + tag + data
        return c + struct.pack('>I', zlib.crc32(tag + data) & 0xffffffff)

    png = b'\x89PNG\r\n\x1a\n'
    png += chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(bytes(raw), 9))
    png += chunk(b'IEND', b'')
    Path(path).write_bytes(png)


def main():
    tag, bundle, image = sys.argv[1:4]
    times = sorted(float(x) for x in (sys.argv[4] if len(sys.argv) > 4 else '100').split(','))
    want_id = int(sys.argv[5]) if len(sys.argv) > 5 else 2
    port = int(os.environ.get('SURF_GDB_PORT', '12399'))

    logs = ROOT / 'run' / 'logs'
    imgs = ROOT / 'run' / 'images'
    logs.mkdir(parents=True, exist_ok=True)
    imgs.mkdir(parents=True, exist_ok=True)
    img = imgs / (tag + '.hfs')
    serial = logs / (tag + '.serial.log')
    qlog = logs / (tag + '.qemu.log')
    if img.exists():
        img.unlink()
    subprocess.run(['cp', '-c', image, str(img)], check=True)

    env = dict(os.environ, NANO7_BLK_IMAGE=str(img), NANO7_BLK_RW='1')
    with open(serial, 'wb') as fs, open(qlog, 'wb') as fq:
        p = subprocess.Popen(
            [QEMU, '-M', 'nano7,entry=0x09e00000,cpsr=0xd3',
             '-device', 'loader,file=%s,addr=0x09e00000,force-raw=on' % bundle,
             '-display', 'none', '-monitor', 'none',
             '-gdb', 'tcp:127.0.0.1:%d' % port],
            stdout=fs, stderr=fq, env=env)

    re_lookup = re.compile(
        rb'N31 LOOKUP id=%d bytes=0x([0-9a-f]+) len=(\d+)' % want_id)
    re_client = re.compile(
        rb'surface id=%d mapped-pixels=([0-9a-f]+)' % want_id)
    va = length = client_va = None
    t0 = time.time()
    r = None
    try:
        for t in times:
            while time.time() - t0 < t:
                if p.poll() is not None:
                    raise SystemExit('qemu exited early: %s' % p.returncode)
                try:
                    data = serial.read_bytes()
                except OSError:
                    data = b''
                m = None
                for m in re_lookup.finditer(data):
                    pass
                if m:
                    va, length = int(m.group(1), 16), int(m.group(2))
                c = None
                for c in re_client.finditer(data):
                    pass
                if c:
                    client_va = int(c.group(1), 16)
                time.sleep(0.5)

            if va is None:
                raise SystemExit('no N31 LOOKUP id=%d in %s' % (want_id, serial))
            if r is None:
                r = RSP('127.0.0.1', port)
            stop = r.halt()
            print('[t=%gs] stop=%s kernelVA=0x%08x len=%s clientVA=%s' %
                  (t, stop, va, length,
                   hex(client_va) if client_va else '?'), flush=True)

            nbytes = min(length, W * H * 4)
            src = 'kernelVA'
            try:
                buf = r.read_mem(va, nbytes)
            except RuntimeError as e:
                print('  kernelVA read failed: %s' % e, flush=True)
                if client_va is None:
                    raise
                src = 'clientVA'
                buf = r.read_mem(client_va, nbytes)

            raw = logs / ('%s.surf%d.%d.raw' % (tag, want_id, int(t)))
            raw.write_bytes(buf)
            png = logs / ('%s.surf%d.%d.png' % (tag, want_id, int(t)))
            write_png(png, W, H, buf)

            nz = 0
            colors = {}
            for i in range(0, len(buf) - 3, 4):
                px = buf[i:i + 4]
                if px[0] or px[1] or px[2]:
                    nz += 1
                colors[px] = colors.get(px, 0) + 1
            top = sorted(colors.items(), key=lambda kv: -kv[1])[:5]
            print('  read %d bytes from %s sha1=%s' %
                  (len(buf), src, hashlib.sha1(buf).hexdigest()), flush=True)
            print('  non-black pixels=%d/%d (%.1f%%) distinct=%d' %
                  (nz, len(buf) // 4, 100.0 * nz / (len(buf) // 4), len(colors)),
                  flush=True)
            for px, cnt in top:
                print('    bgra=%s count=%d' % (px.hex(), cnt), flush=True)
            print('  wrote %s' % png, flush=True)
            r.resume()
    finally:
        p.kill()
        try:
            p.wait(timeout=10)
        except Exception:
            pass
        if img.exists():
            img.unlink()


if __name__ == '__main__':
    main()
