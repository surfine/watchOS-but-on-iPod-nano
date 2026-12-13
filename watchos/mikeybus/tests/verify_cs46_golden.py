#!/usr/bin/env python3
"""Verify NANO7_CS46_LOG write sequence against lightning-earpods.md §6 & §7 golden order."""
import sys

GOLDEN_STAGE_AB = [
    ("00", "03", "1", "02"),    # Stage A: ChipCfg hold
    ("0c", "03", "2", "0000"),  # WakeCfg clear bit1 (from 02 00 -> 00 00)
    ("0e", "71", "3", "00008c"),
    ("0f", "43", "1", "a6"),    # HsSwCfg CTIA
    ("0f", "07", "1", "00"),    # HsDetCtrl2
    ("00", "63", "1", "cc"),    # 48 kHz
    ("07", "03", "1", "04"),    # Mixer 24-bit
    ("07", "43", "1", "c4"),    # MixerInSel MikeyBus ch0/ch1
    ("07", "53", "2", "0001"),
    ("06", "03", "1", "38"),    # HpCfg power on
    # Stage B
    ("00", "03", "1", "02"),
    ("00", "63", "1", "cc"),
    ("08", "03", "1", "06"),    # EQ config
    ("08", "73", "60", None),   # 60-byte unity biquad
    ("08", "03", "1", "07"),
    ("07", "03", "1", "04"),
    ("07", "17", "1", "00"),
    ("07", "1f", "1", "00"),
    ("07", "43", "1", "c4"),
    ("07", "53", "2", "0001"),
    ("11", "73", "5", "00000c01ca"),
    ("11", "73", "5", "0c00010100"),
    ("11", "73", "5", "3000080130"),
    ("11", "73", "5", "00000c0100"),
    ("06", "03", "1", "38"),
    ("06", "07", "1", "00"),
    ("00", "27", "1", "a1"),
    ("06", "13", "2", None),    # HpAnaVol
    ("06", "1b", "2", None),    # HpDigVol
    ("00", "03", "1", "00"),    # StartAudio (release ChipCfg hold)
    # Inline remote init (§7)
    ("10", "0b", "1", "20"),
    ("10", "0b", "1", "e0"),
    ("0f", "43", "1", "a6"),
    ("0f", "07", "1", "00"),
    ("10", "13", "1", "3c"),
    ("10", "17", "1", "8f"),
    ("10", "0f", "1", "5f"),
    ("10", "03", "1", "c1"),
    ("10", "03", "1", "e1"),
    ("10", "fb", "1", "60"),
    ("10", "ff", "1", "dc"),
]

def main():
    path = sys.argv[1]
    lines = [l.strip() for l in open(path) if l.strip()]
    if len(lines) < len(GOLDEN_STAGE_AB):
        print(f"FAIL: got {len(lines)} writes, expected at least {len(GOLDEN_STAGE_AB)}")
        sys.exit(1)
    mismatches = 0
    for i, (ep, cmd, ln, data) in enumerate(GOLDEN_STAGE_AB):
        parts = dict(tok.split("=", 1) for tok in lines[i].split()[1:])
        ok = (parts.get("ep") == ep and parts.get("cmd") == cmd and parts.get("len") == ln)
        if ok and data is not None:
            ok = (parts.get("data") == data)
        if not ok:
            print(f"MISMATCH #{i}: got '{lines[i]}' expected ep={ep} cmd={cmd} len={ln} data={data}")
            mismatches += 1
    if mismatches == 0:
        print(f"PASS: all {len(GOLDEN_STAGE_AB)} CS46L05 Stage A/B + remote writes match golden sequence (total logged={len(lines)})")
        sys.exit(0)
    sys.exit(1)

if __name__ == "__main__":
    main()
