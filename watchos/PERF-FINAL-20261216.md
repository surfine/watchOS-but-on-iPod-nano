# Performance final checkpoint (2026-12-16)

This is the validated quiet configuration delivered by the NanoEmu performance
work. The image and kernel are build artifacts and are not stored in git.

## Final artifacts (external)

- Image: `t8final_opt2.img` — sha256
  `30c01d938ccc8c3cf6ff33f0ebae8291b292fc21b5ef9fc545735cf58e32a582`
- Kernel: `xnu_quiet_opt.bin` — sha256
  `27e7afb81c1ce27300c0b1f1d42788b6129b6d4c9bc831e7765e7fb7c6b210a8`
- Userland shim embedded in the image:
  `libn31ui_fastpath_cache.dylib` — sha256
  `9291a2e821973ea52a5fd9c2f502af73b6b9e9fd66d7b825c32fc585ada5ca17`

The image is based on release-test8 with syslogd parked, the K12 Carousel-only
ORB long-press fix, the fast-path NGL shim, and the Carousel preference switch
`DisablePrelauncher=true` / `PrelauncherDisabled=true`. The kernel includes
0057 (30 Hz vsync), 0058 (diag log gate), 0061 (`n31_diag` gate), 0062-0065
(upstream LZ4 codec), and 0066 (memory thresholds: WARN 42 / CRIT 62).

To reproduce the Carousel setting on a mounted image, use:

    python3 watchos/rebuild/24-set-carousel-prelauncher.py /Volumes/<volume>

`--on` restores the stock prelauncher.

## Measured results

- Three quiet cold boots (`opt2c1/2/3`, 200 s each): Hermès at 195 s, 0 panic,
  0 Terminating app, 0 EXC.
- Face clear + 1/303 blend fast paths: Hermes face 160-200 s Carousel CPU
  74.8% -> 65.6% (A/B, 320 s runs).
- Rebuilt NGSB shader cache: compile_ms 345 -> 21 ms.
- Memory 0066 long A/B (700 s): min free 99 -> 208, max slabs 3066 -> 2290,
  max stored 9169 -> 7545; no panic; kills were stage-1 idle-exit only.
- Carousel prelauncher disabled (diagnostic, 320 s): at t=300 s all four
  background preload processes were gone; idle 95% vs 74-81% baseline;
  z_stored 4431/1287 vs 6466/1815; free 453 vs 283. Music quiet tap->root
  about 60 s; World Clock / Calendar / Activity still launch (20.4 / 30.1 /
  25.1 s in the diagnostic smoke run).
- Selective NEON varying and sampler fast path were measured and reverted;
  neither improved the A/B. MBX offload was stopped (15.9% fragment ceiling).

## Known limits

The Calendar EventKit authorization loop (missing tccd, error 1014) is not
fixed in this checkpoint. Glance bundles and the 14 watch-face resources are
present, but each glance and watch face was not individually runtime-tested.
No real-hardware tests were run. The Apple-derived shader cache blob and the
image itself are local-only.
