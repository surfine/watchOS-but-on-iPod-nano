# NanoTranslate

**Experimental, paused.** NanoTranslate is for the iPod nano 6, not the nano 7. It has never run on a real iPod.

The nano 6 has an ARM1176 CPU (ARMv6). watchOS 2 is built for armv7k. NanoTranslate translates armv7k code to ARMv6 on a Mac, ahead of time, so the iPod runs ordinary ARMv6 code with no JIT and no CPU emulator on the device. Each translated function keeps its original address, calling convention and data layout, so untranslated code can still call it.

The nano 7 does not need this: its Cortex-A5 runs armv7k code directly.

## What has been checked

All checks below ran on a Mac. The ARMv6 results come from Unicorn's ARM1176 model, compared with its Cortex-A7 model. Passing them shows the two models agree; it does not show that a real nano 6 behaves the same.

| Check | Result |
| --- | --- |
| libz adler32 and crc32 | 42 of 42 inputs match |
| libsystem_c: qsort, bsearch, strtol, strtoul, atoi | 180 of 180 |
| 15 libsystem_m functions | 584 of 584, bit for bit |
| memmove and memset replacements, with overlapping and unaligned buffers | 400 of 400 |
| String functions in `/usr/lib/dyld` | 1080 of 1080 |
| Lowering fuzz (`tests/fuzz_lowering.py`, needs no Apple files) | 69 of 69 cases |
| Functions in the whole watchOS 2.2.2 shared cache | 93.58% translated, 5.94% run as they are, 0.48% blocked |
| ARMv6 kernel for the nano 6 | Links; never booted |

Not done: running translated code on a nano 6, loading `.nt` files from the kernel, and C++ exceptions thrown through translated code.

## Layout

| Path | Contents |
| --- | --- |
| `nt/xlate.py` | Decoder and the ARMv7 to ARMv6 lowering |
| `nt/macho.py` | Reads the dyld shared cache and Mach-O files |
| `nt/difftest.py` | Runs the same function on both CPU models and compares |
| `nt/ntformat.py` | The `.nt` file format; see `docs/NTFORMAT.md` |
| `replacements/` | Hand-picked ARMv6 versions of hot functions (from musl, n72 and zlib; see `docs/SOURCES.md`) |
| `tools/ntc.py` | Translates a set of functions and writes the `.nt` file |
| `tools/coverage.py`, `tools/hotspots.py` | Coverage of a whole cache, and hot functions from an emulator run |
| `tools/qemu-plugin/` | A QEMU block counter, GPL-2.0-or-later, adapted from QEMU's hotblocks plugin |
| `kernel/` | Patches and build script for the ARMv6 kernel |
| `docs/DESIGN.md` | How the translator works |

## Running the tests

```bash
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/python tests/fuzz_lowering.py
NT_DSC=/path/to/dyld_shared_cache_armv7k tests/run_all.sh
```

`run_all.sh` needs the shared cache from your own watchOS 2.2.2 restore image. It is not in this repository.
