#!/usr/bin/env python3
"""gdb_probe_test.py -- find out how this NanoEmu QEMU gdbstub accepts an
interrupt while the guest is running.

  python3 -I tools/gdb_probe_test.py <tag> <bundle> <image> <seconds>
"""
import os
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
QEMU = os.environ.get(
    'NANOEMU_QEMU',
    '/tmp/n31w/src/third_party/NanoEmu/emulator/build/qemu-system-arm')
port = int(os.environ.get('SURF_GDB_PORT', '12398'))

tag, bundle, image = sys.argv[1:4]
secs = float(sys.argv[4]) if len(sys.argv) > 4 else 40.0
logs = ROOT / 'run' / 'logs'
imgs = ROOT / 'run' / 'images'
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


def drain(s, t):
    s.settimeout(t)
    out = b''
    end = time.time() + t
    while time.time() < end:
        try:
            b = s.recv(65536)
        except socket.timeout:
            break
        except OSError as e:
            out += ('<err %s>' % e).encode()
            break
        if not b:
            out += b'<closed>'
            break
        out += b
    return out


def pkt(x):
    b = x.encode()
    return b'$' + b + b'#%02x' % (sum(b) & 0xff)


try:
    time.sleep(secs)
    s = socket.create_connection(('127.0.0.1', port), timeout=10)
    print('connected', flush=True)
    print('A) raw on connect:', drain(s, 1.0), flush=True)

    s.sendall(pkt('?'))
    print('B) after ?: ', drain(s, 2.0), flush=True)

    s.sendall(b'\x03')
    print('C) after 0x03:', drain(s, 3.0), flush=True)

    s.sendall(pkt('vCtrlC'))
    print('D) after vCtrlC:', drain(s, 3.0), flush=True)

    s.sendall(pkt('c'))
    print('E) after c:', drain(s, 2.0), flush=True)
    s.sendall(b'\x03')
    print('F) after c+0x03:', drain(s, 3.0), flush=True)

    # if we are stopped now, a memory read should answer
    s.sendall(pkt('m4000000,10'))
    print('G) mem read:', drain(s, 2.0), flush=True)
finally:
    p.kill()
    try:
        p.wait(timeout=10)
    except Exception:
        pass
    if img.exists():
        img.unlink()
