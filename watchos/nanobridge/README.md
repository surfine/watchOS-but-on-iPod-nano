# NanoBridge

NanoBridge holds the side projects that feed the main watchOS line: repeatable baselines, precompiled shaders, and the first kernel work for watchOS 4.3.2. Only the patches and measuring tools are here; the run logs stay with the author.

All numbers below come from NanoEmu, QEMU or Unicorn. None was measured on a real iPod.

## nb06-w432: kernel work for watchOS 4.3.2

watchOS 4.3.2 does not reach its interface on the nano 7 yet. NanoBridge found the first three things it asks of the kernel that the nano kernel did not provide, and patched them:

| Patch | What it adds |
| --- | --- |
| `nb06-0001` | Mach trap 43, `mach_generate_activity_id` |
| `nb06-0002` | `proc_pidinfo` flavor 22, `PROC_PIDREGIONPATHINFO2` |
| `nb06-0003` | Mach trap 50, special reply ports and `MACH_RCV_SYNC_WAIT` |
| `nb06-0004` | Four 1 KB L2 page tables share one 4 KB page |
| `nb06-0005` | Nests the shared region through `pmap_nest`. Unfinished and paused |

With 0001 to 0003, the system-call probe in `tests/nb06_probe.c` went from 3 of 21 checks to 33 of 33. The interface still does not appear. Page tables were then found to take 54% of wired memory, about 19 MB at boot, because each 1 MB section took a whole 4 KB page for a 1 KB table.

`nb06-0004` fixes that. On 4.3.2 page tables fell from 4,947 pages to 3,541. On watchOS 2.2.2 they fell by 37%, and wired memory by about 2.5 MB. It is now part of the default watchOS 2.2.2 kernel as `watchos/patches/0028-nb06-pmap-l2-share.patch`, turned on with the boot argument `nb06_l2s=1`.

`patches/diag/` holds diagnostic patches that only print counters.

## nb05-shader-aot: precompiled shaders

The watch faces in watchOS 2.2.2 compile their GLSL shaders at boot. These tools compile them on a Mac instead, into an NGSB file that ships with the graphics library. The loader is `watchos/nanogles/sw/ngsl_cache.c` in the main tree.

| Measure | Before | With NGSB |
| --- | --- | --- |
| Shader compiling during boot (157 compiles, emulator) | 3,545 ms | 53 ms |
| Memory kept per shader (Mac) | 1,960 bytes | 192 bytes |

The output is bit for bit the same as compiling at boot. `tools/ngsl_native.c` goes further and turns a shader into native ARM code, which runs 3.99 times fewer emulated instructions overall. In the emulator, no frame-rate gain could be measured from native code, so it is not used.

`tools/build_corpus.py` collects the shaders from your own copy of the watchOS shared cache; set `NT_DSC` to its path. Apple's shader sources are not in this repository. The formats are described in `FORMAT.md` and `CACHE-KEY.md`.

## nb00-baseline: repeatable runs

`tools/` boots a fixed set of inputs, drives the emulator through a scripted scenario, and records which state each run reached: booted, App Grid, Settings, and so on. `compare_builds.py` compares two builds on the same scenario. With these tools, both watchOS 2.1 and 2.2.2 reached Settings, then General, from both the frozen and the rebuilt inputs.

## Building

`nb06-w432/build-kernel.sh` needs `SRC` set to the repository root. `tests/build-probe.sh` needs `LD` set to the `arm-apple-darwin11-ld` built by `watchos/rebuild/01-build-core.sh`.
