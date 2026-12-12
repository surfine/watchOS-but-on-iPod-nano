#!/usr/bin/env python3
"""avc_qtest.py -- run the stock driver's register sequence against the nano7-avc device
inside the real emulator (qtest: no guest code runs, MMIO and RAM are driven directly),
and print the MD5 of every picture read back from guest RAM, repacked as yuv420p.
tools/avcdec-test.sh does the same against the model on the host; this checks that the
device is mapped at 0x38f00000, reaches guest RAM and finishes every kick.

  avc_qtest.py QEMU FILE.264 WIDTH HEIGHT STATEDIR > md5s
Prints FAIL lines and exits 1 on any check that does not hold."""
import hashlib, subprocess, sys

qemu, path, w, h, sdir = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
B = 0x38f00000
INPUT = 0x08100400                     # 1 KB aligned page + offset 0
YBUF = lambda i: 0x08200000 + i * 0x40000
CBUF = lambda i: YBUF(i) + 0x20000
p = subprocess.Popen([qemu, '-M', f'nano7,state-dir={sdir}', '-qtest', 'stdio', '-display', 'none',
                      '-machine', 'accel=qtest'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                     stderr=subprocess.DEVNULL, text=True)
fails = 0


def cmd(line):
    p.stdin.write(line + '\n'); p.stdin.flush()
    while True:
        r = p.stdout.readline()
        if not r:
            raise SystemExit('qemu exited')
        if r.startswith('OK') or r.startswith('FAIL') or r.startswith('ERR'):
            return r.split()


def wr(off, v): cmd(f'writel 0x{B + off:x} 0x{v & 0xffffffff:x}')
def rd(off): return int(cmd(f'readl 0x{B + off:x}')[1], 16)
def fail(msg):
    global fails
    print('FAIL', msg); fails += 1


data = open(path, 'rb').read()
nals, i = [], 0
while True:
    a = data.find(b'\0\0\1', i)
    if a < 0: break
    a += 3
    b = data.find(b'\0\0\1', a)
    end = len(data) if b < 0 else (b - 1 if data[b - 1] == 0 else b)
    nals.append(data[a:end]); i = a if b < 0 else b
    if b < 0: break

W = (w + 15) & ~15
pic = 0
for nal in nals:
    cmd(f'write 0x{INPUT:x} {len(nal)} 0x{nal.hex()}')
    wr(0x1004, 0x7ff)
    if rd(0x1004) & 1: fail('reset busy')
    wr(0x1200, INPUT >> 10); wr(0x180c, INPUT & 0x3ff); wr(0x1810, (INPUT & 0x3ff) + len(nal))
    wr(0x1628, rd(0x1628) & ~0x1ff); wr(0x1814, 0x20); wr(0x1818, 8)
    wr(0x1804, rd(0x1804) | 1); wr(0x1600, (rd(0x1600) & ~0xfff) | 0x801)
    hdr = rd(0x1628)
    if not hdr & 0x100: fail('NAL header not ready')
    if hdr & 0x1f not in (1, 5): continue
    slot = pic % 20
    wr(0x120c + 4 * slot, YBUF(slot) >> 10); wr(0x125c + 4 * slot, CBUF(slot) >> 10)
    wr(0x106c, (3 + slot) | (23 + slot) << 8); wr(0x1078, 0); wr(0x1000, 1)
    st = rd(0x1074)
    if st != 1: fail(f'picture {pic}: status 0x{st:x}')
    wr(0x1074, st); wr(0x10c0, 0)
    y = bytes.fromhex(cmd(f'read 0x{YBUF(slot):x} {W * h}')[1][2:])
    c = bytes.fromhex(cmd(f'read 0x{CBUF(slot):x} {W * ((h + 1) // 2)}')[1][2:])
    cw = (w + 1) // 2
    out = b''.join(y[r * W:r * W + w] for r in range(h))
    for k in (0, 1):
        out += b''.join(c[r * W + k:r * W + 2 * cw:2] for r in range((h + 1) // 2))
    print(hashlib.md5(out).hexdigest()); sys.stdout.flush()
    pic += 1
p.terminate(); p.wait(timeout=10)      # qtest does not exit on EOF
sys.exit(1 if fails else 0)
