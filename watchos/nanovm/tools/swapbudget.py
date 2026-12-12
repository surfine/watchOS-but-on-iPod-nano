#!/usr/bin/env python3
"""swapbudget.py -- NAND swap write-budget arithmetic for NanoVM (ADR 0007).

Reads results/profile/hb-runs.tsv (page-out rates measured in NanoEmu) and
shows (a) what writing every page-out to NAND would cost, (b) how much a
token-bucket budget can absorb, (c) NAND wear for the budget under stated
assumptions. Wear assumptions are NOT measured for the nano 6 NAND part.
Usage: swapbudget.py [budget_MiB_per_day] [compressed_bytes_per_page]
"""
import csv, sys
budget = float(sys.argv[1]) if len(sys.argv) > 1 else 32.0
cbytes = float(sys.argv[2]) if len(sys.argv) > 2 else 2048.0
rows = [r for r in csv.DictReader(open('results/profile/hb-runs.tsv'), delimiter='\t') if int(r['t']) >= 120]
rates = sorted(int(r['po']) / int(r['t']) for r in rows)
q = lambda p: rates[min(len(rates) - 1, int(p * len(rates)))]
print(f'# {len(rows)} NanoEmu runs (t>=120 s); compressed page = {cbytes:.0f} B; budget = {budget:.0f} MiB/day')
for name, p in (('p50', .5), ('p90', .9), ('p99', .99)):
    r = q(p); gib = r * cbytes * 86400 / 2**30
    print(f'page-out {name}: {r:7.1f} pages/s -> all-to-NAND {gib:8.1f} GiB/day; budget covers {budget*2**20/cbytes/86400/r*100:.4f}% of page-outs')
pages_day = budget * 2**20 / cbytes
print(f'budget absorbs {pages_day:.0f} compressed pages/day = {pages_day*4096/2**20:.0f} MiB of RAM pages, i.e. useful only for a STABLE cold set')
for cap_gib, pe, wa in ((8, 3000, 4), (16, 3000, 4), (8, 1000, 8)):
    life_tb = cap_gib * pe / wa / 1024
    yrs = life_tb * 2**40 / (budget * 2**20) / 365
    print(f'assumed NAND {cap_gib} GiB, {pe} P/E, WA {wa}: endurance ~{life_tb:.1f} TiB host writes; budget alone uses it in {yrs:,.0f} years')
