# NanoVM

NanoVM is the memory work for watchOS on the iPod nano 7. The nano 7 has 64 MB of RAM, and the kernel gives the system about 55.8 MiB of it. NanoVM measures where that memory goes and tries changes to the kernel's compressed-memory pager (`n31_zpager`).

**None of these patches is in the default kernel.** The kernel change from this work that did ship is the page-table sharing patch, `watchos/patches/0028-nb06-pmap-l2-share.patch`. It came from NanoBridge.

## What the measurements found

All numbers come from NanoEmu, not from a real iPod.

- When watchOS 2.2.2 sits idle, Carousel is the largest user of memory at 18.1 MiB. About 17 MiB could be dropped and read back from disk, and about 19 MiB could be compressed.
- Patch 0001 replaces the pager's fixed-size slabs with a log-structured pool. In simulation on recorded traces, the pool is 19% to 33% smaller. In the emulator, the first trial found a panic in its statistics reader, which was fixed. The fixed version still did not pass the pool-size test it had to pass to be adopted.
- 0001 was then split into four separate changes, and each was measured on its own. None saved a measurable number of pages. Storing same-filled pages for free saved about 20 pages, but its lookup table cost 12. Raising the size limit for compressed pages to 3 KiB stalled the system after about 290 seconds.

The current compressor stays the default. The patches are kept because the A/B runs are not finished.

## Layout

| Path | Contents |
| --- | --- |
| `patches/` | Kernel patches 0001 to 0005, and the scripts that generate them; see `patches/README.md` |
| `src/nvm_zpool.c` | The log-structured pool |
| `src/probe/` | The memory probe that prints the `[NVM]` lines (patches 0002 and 0005) |
| `bench/` | Pool and codec benchmarks for the Mac and for ARM1176 |
| `tools/` | Turns emulator logs into memory reports, and drives A/B runs |
| `docs/ADR/` | Design decisions, one file each |
| `third_party/` | lz4 (BSD-2-Clause) and WKdm from XNU. minilzo is GPL and not included; see `third_party/README.md` |

Apply the patches to a copy of this repository, never to your working tree. `tools/nvm-drive.py` and `tools/nvm-queue.sh` need `N7_ROOT` set to the folder that holds this checkout as `src/`, next to the emulator's `run/` folder.
