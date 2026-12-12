#!/usr/bin/env python3
"""Experiment A (E-14), part that needs no new boot: pull memory numbers that the N31 kernel
already prints into existing NanoEmu serial logs. Every number keeps its log line number.
Sources: [N31-HB] (pexpert/arm/pe_s5l8740_n31.c:1533, vm_page_*_count + LZ4 pager stats),
N31-PROCS (bsd/kern/bsd_init.c:1167, get_task_resident_size, only processes >= 256 KiB),
N31-ZONES (zone totals). Page size 4 KiB. These are emulator measurements.

usage: mem_from_logs.py SERIAL_LOG [SERIAL_LOG ...]
"""
import re, sys
HB = re.compile(r"\[N31-HB t=(\d+)s\] free=(\d+) act=(\d+) inact=(\d+) wire=(\d+) thr=\d+ z=(\d+)/(\d+)\(")
PR = re.compile(r"N31-PROCS\(t=(\d+)s\): (.*)")
ZN = re.compile(r"N31-ZONES: total=(\d+)KiB\(used=(\d+)KiB\)")
MK = re.compile(r"mvc viewDidAppear|non-Carousel app=(\S+)|\[MF\] ready")
for path in sys.argv[1:]:
    print(f"==== {path}")
    hb = {}
    for ln, raw in enumerate(open(path, "rb"), 1):
        line = raw.decode("utf-8", "replace").rstrip("\r\n")
        if (m := HB.search(line)):
            t = int(m[1]); f, a, i, w, z, sl = map(int, m.groups()[1:])
            hb[t] = ln
            if t % 30 == 0:
                used = a + i + w
                print(f"L{ln} HB t={t}s free={f} active={a} inactive={i} wire={w} -> used(a+i+w)={used} "
                      f"({used*4/1024:.1f} MiB) total={f+used} ({(f+used)*4/1024:.1f} MiB); "
                      f"LZ4 stored={z} pages in {sl} slab pages ({sl*4/1024:.1f} MiB, inside wire)")
        elif (m := PR.search(line)):
            items = re.findall(r"(\S+)\((\d+)\)=(\d+)K", m[2])
            tot = sum(int(k) for nm, _, k in items if nm != "kernel_task")
            print(f"L{ln} PROCS t={m[1]}s user-process resident sum (no kernel_task)={tot} KiB ({tot/1024:.1f} MiB) "
                  f"[shared pages counted once per process]: " +
                  " ".join(f"{n}={int(k)//1024 if int(k)>=1024 else k}{'M' if int(k)>=1024 else 'K'}" for n, _, k in items))
        elif (m := ZN.search(line)):
            print(f"L{ln} ZONES total={m[1]} KiB used={m[2]} KiB")
        elif (m := MK.search(line)) and "Carousel" not in (m[1] or ""):
            last = max(hb) if hb else 0
            print(f"L{ln} MARK after HB t={last}s: {line.strip()[:120]}")
