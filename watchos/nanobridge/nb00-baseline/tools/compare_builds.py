#!/usr/bin/env python3
"""Compare the NB-00 rebuilds with the frozen binaries and say exactly how they differ.

    python3 -B tools/compare_builds.py --work /private/tmp/nb00 --inputs inputs --frozen frozen

Normalisations, and nothing else:
  * build paths: the kernel embeds __FILE__ paths. Rebuilds run in a directory with the same length as
    the original build directory, and that path is replaced byte for byte before comparing.
  * the kernel string table is compared as a set after mapping every build path to <SRC> and dropping
    the two build-time stamp lines ("Darwin Kernel Version ..." and "... user(rcbuilder) ...").
  * Mach-O dylibs: SHA-256 first; if that differs, md5 with LC_UUID zeroed (watchos/tools/machash.py).
  * disk images: file tree and per-file SHA-256 of the two mounted volumes (read-only attach).
"""
import argparse
import hashlib
import os
import re
import subprocess
import sys
import tempfile


def sha(p):
    h = hashlib.sha256()
    with open(p, "rb") as fh:
        for b in iter(lambda: fh.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def bytediff(a, b):
    n = min(len(a), len(b))
    d = [i for i in range(n) if a[i] != b[i]]
    cl, s, p = [], None, None
    for i in d:
        if s is None or i > p + 16:
            if s is not None:
                cl.append((s, p))
            s = i
        p = i
    if s is not None:
        cl.append((s, p))
    return len(d) + abs(len(a) - len(b)), cl


STAMP = re.compile(rb"Darwin Kernel Version|[A-Za-z0-9_.-]+\(rcbuilder\)|^[0-9a-zA-Z]{9}$")
PATHS = re.compile(rb"/private/tmp/(?:nb00/k[a-z0-9]+|b21/src|n31all/k|n31w/src)")


def strset(blob):
    out = set()
    for m in re.finditer(rb"[\x20-\x7e]{6,}", blob):
        s = PATHS.sub(b"<SRC>", m.group(0))
        if not STAMP.search(s):
            out.add(s)
    return out


def kernel(name, mine, ref, mine_path, ref_path):
    a, b = open(mine, "rb").read(), open(ref, "rb").read()
    if mine_path and ref_path and len(mine_path) == len(ref_path):
        a = a.replace(mine_path.encode(), ref_path.encode())
    n, cl = bytediff(a, b)
    sa, sb = strset(a), strset(b)
    print("[%s] %s vs %s" % (name, mine, ref))
    print("   sha256 mine %s  ref %s" % (sha(mine)[:16], sha(ref)[:16]))
    print("   sizes %d / %d; differing bytes after path normalisation: %d in %d clusters" % (len(a), len(b), n, len(cl)))
    print("   string table: %d only in rebuild, %d only in reference (paths -> <SRC>, build stamps dropped)" %
          (len(sa - sb), len(sb - sa)))
    for s in sorted(sa - sb)[:6]:
        print("     + %r" % s[:110])
    for s in sorted(sb - sa)[:6]:
        print("     - %r" % s[:110])


def dylib(name, mine, ref, machash):
    s1, s2 = sha(mine), sha(ref)
    print("[%s] sha256 %s %s -> %s" % (name, s1[:16], s2[:16], "IDENTICAL" if s1 == s2 else "differs"))
    if s1 != s2 and os.path.exists(machash):
        r = subprocess.run([sys.executable, "-I", machash, "--same", mine, ref], capture_output=True, text=True)
        print("   machash: %s" % (r.stdout.strip() or r.stderr.strip()))


def tree(mnt):
    out = {}
    for d, _dirs, files in os.walk(mnt):
        for f in files:
            p = os.path.join(d, f)
            rel = os.path.relpath(p, mnt)
            if rel.startswith((".fseventsd", ".Trashes", ".HFS+ Private", ".journal")):
                continue
            try:
                out[rel] = sha(p) if not os.path.islink(p) else "link:" + os.readlink(p)
            except OSError as e:
                out[rel] = "unreadable:%s" % e.errno
    return out


def attach(img):
    mnt = tempfile.mkdtemp(prefix="nb00cmp")
    r = subprocess.run(["hdiutil", "attach", "-readonly", "-noverify", "-nobrowse", "-imagekey",
                        "diskimage-class=CRawDiskImage", "-mountpoint", mnt, img], capture_output=True, text=True)
    dev = re.findall(r"(/dev/disk\d+)", r.stdout)
    return mnt, (dev[0] if dev else None)


def image(name, mine, ref):
    print("[%s] %s vs %s" % (name, mine, ref))
    m1, d1 = attach(mine)
    m2, d2 = attach(ref)
    try:
        t1, t2 = tree(m1), tree(m2)
    finally:
        for d in (d1, d2):
            if d:
                subprocess.run(["hdiutil", "detach", d], capture_output=True)
    only1 = sorted(set(t1) - set(t2)); only2 = sorted(set(t2) - set(t1))
    chg = sorted(k for k in set(t1) & set(t2) if t1[k] != t2[k])
    print("   files: rebuild %d, reference %d; only in rebuild %d, only in reference %d, content differs %d" %
          (len(t1), len(t2), len(only1), len(only2), len(chg)))
    for lab, lst in (("+", only1), ("-", only2), ("~", chg)):
        for k in lst[:25]:
            print("     %s %s" % (lab, k))
        if len(lst) > 25:
            print("     %s ... %d more" % (lab, len(lst) - 25))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--inputs", required=True)
    ap.add_argument("--frozen", required=True)
    a = ap.parse_args()
    W, I, F = a.work, a.inputs, a.frozen
    out = os.path.join(W, "out")
    machash = os.path.join(W, "sb", "src", "watchos", "tools", "machash.py")
    mk = "xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel"
    if os.path.exists(os.path.join(W, "ks", mk)):
        kernel("kernel 2.1 / mach_kernel vs build/2.1-kernel's own object", os.path.join(W, "ks", mk),
               os.path.join(F, "2.1-kernel", mk), "/private/tmp/nb00/ks", "/private/tmp/b21/src")
    if os.path.exists(os.path.join(out, "xnu21.bin")):
        kernel("kernel 2.1 / locked bundle vs the device-verified release", os.path.join(out, "xnu21.bin"),
               os.path.join(I, "w21", "xnu_watchos-2.1.bin"), "/private/tmp/nb00/ks", "/private/tmp/n31w/src")
    if os.path.exists(os.path.join(out, "xnu222_all.bin")):
        kernel("kernel 2.2.2 / bundle vs frozen run/xnu_w221_all.bin", os.path.join(out, "xnu222_all.bin"),
               os.path.join(I, "w222", "xnu_w221_all.bin"), "/private/tmp/nb00/kp", "/private/tmp/b21/src")
    for n in ("libn31ui_nglr.dylib", "libn31bb.dylib"):
        if os.path.exists(os.path.join(out, n)):
            dylib("shim 2.2.2 / " + n, os.path.join(out, n), os.path.join(I, "w222", n), machash)
    img = os.path.join(W, "img21", "watchOS 2.1.img")
    if os.path.exists(img):
        print("[image 2.1] sha256 rebuild %s  device %s" % (sha(img)[:16], sha(os.path.join(F, "images", "watchOS-2.1.img"))[:16]))
        image("image 2.1 / rebuild-watchos21.sh output vs device image", img, os.path.join(F, "images", "watchOS-2.1.img"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
