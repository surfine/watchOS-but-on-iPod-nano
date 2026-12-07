# watchOS-but-on-iPod-nano

**Meet the world’s lightest watchOS device at just 31 grams.**

`watchOS-but-on-iPod-nano` is an independent derivative project built on [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) that brings **Apple watchOS (1.0 / 2.1 / 3.0)** to the **7th-generation iPod nano** (`S5L8740` / `N31`, Cortex-A5, 62 MB RAM, 240×432 display) — **no iPhone pairing required**.

Instead of being tethered to an iPhone Companion app, this project turns the iPod nano 7G into a standalone pocket wearable with:
- **Interactive watchOS 2.1 Carousel UI**: Real-time watch faces, 18-icon hexagonal App Grid, multi-app switching, 5-key hardware button mapping (`Home` / `Vol+` / `Vol-` / `Play/Pause` / `Power`), and touch forwarding (`NanoSettings`, `NanoStopwatch`, `NanoAlarm`, `NanoCalendar`, `NanoMusic`).
- **3.5mm Headphone Audio & Mac CoreAudio Output**: Full `mediaserverd` → `IOAudio2Device` → `I2S0` + `DMA1` → `CLI1599A1` codec pipeline (including polled SPI0 support and `-audiodev coreaudio` live speaker output in NanoEmu).
- **Untethered Mac Music Sync (No iPhone Needed)**:
  - **Tier 1 (Offline & USBMux/AFC Sync)**: Convert `.mp3` / `.m4a`, `.m3u` / `.m3u8`, Apple Music `Library.xml`, or macOS `Music.app` playlists (with embedded cover art) directly into `iTunes_Control/` + `MediaLibrary.sqlitedb`, or push live over USBMux / AFC (`afcclient`).
  - **Tier 2 (Finder / iTunes Native Disguise & `atc` Bridge)**: Device-side `libn31sync.dylib` (`lockdownd.watch` `MGCopyAnswer` iPod7,1 disguise + `atc` `ATLockdownListener` USB sync activation) and Mac-side `finder_bridge.py` (`lockdownd` + `AFC` + `AirTraffic` protocol translator).

---

## Current Status

| Target | Status | Notes |
| --- | --- | --- |
| **watchOS 2.1 (13S661)** | **Working in NanoEmu** | Full interactive loop: watch faces, 18-icon App Grid, Settings (+ General), running Stopwatch, Alarm, 5-key mapping, 3.5mm/CoreAudio PCM playback, offline & USBMux sync tooling |
| **watchOS 1.0 (12S12130e SwitchBoard)** | **Working in NanoEmu** | Factory SwitchBoard UI renders; touch → app launch (Console Ver 1.21); `deploy-watchos1.sh` ready for real hardware |
| **watchOS 3.0 (14S281a InternalUI)** | **Experimental** | `launchd`, `backboardd`, `Carousel` boot and reach `SwapEnd(0x220)`; the 2.1 CPU-compositor shim loads inside the 3.0 `Carousel`, but `Carousel` is still killed before its UI appears — no 3.0 pixels yet |
| **Lightning Audio (USB Host / UAC)** | Planned | Phase 3 (current phase focuses on 3.5mm jack + Mac CoreAudio output) |

---

## Screenshots

Every frame below is a NanoEmu QMP screendump of the 240x432 nano display (raw captures in `watchos/run/logs/`, copies kept next to this file in `watchos/screenshots/`).

### watchOS 2.1 (13S661) — Carousel

| App Grid | Settings | Settings → General |
| --- | --- | --- |
| ![watchOS 2.1 hexagonal App Grid](watchos/screenshots/watchos21-appgrid.png) | ![watchOS 2.1 Settings list](watchos/screenshots/watchos21-settings.png) | ![watchOS 2.1 Settings General](watchos/screenshots/watchos21-settings-general.png) |

| Crown-scrolled list | Stopwatch | Alarm | X-Large watch face |
| --- | --- | --- | --- |
| ![watchOS 2.1 scrolled Settings list](watchos/screenshots/watchos21-settings-scroll.png) | ![watchOS 2.1 Stopwatch](watchos/screenshots/watchos21-stopwatch.png) | ![watchOS 2.1 Alarm](watchos/screenshots/watchos21-alarm.png) | ![watchOS 2.1 X-Large watch face](watchos/screenshots/watchos21-watchface.png) |

All of these are driven by real events, not staged frames: the App Grid is the launcher's
own 18-icon honeycomb, the list is scrolled with the crown, the stopwatch runs on the
system clock, and the foreground apps are the stock watchOS 2.1 binaries.

### watchOS 1.0 (12S12130e) — factory SwitchBoard

| SwitchBoard main screen | Console (launched by touch) |
| --- | --- |
| ![watchOS 1.0 SwitchBoard](watchos/screenshots/watchos1-switchboard.png) | ![watchOS 1.0 Console app](watchos/screenshots/watchos1-console.png) |

---

## The watchOS 1.0 route (12S12130e SwitchBoard): how the nano first ran a watch OS

watchOS 1.0 was the first watch OS to actually **render on the nano**, and almost every
technique the 2.1 and 3.0 lines rely on came out of that route. It is worth keeping the
playbook, because it is the difference between boots and renders.

**What it is.** The factory image `OkemoJade 12S12130e` (NonUI / SwitchBoard build,
`ProductVersion 8.0`) is the only *complete* watchOS 1.0 system that exists publicly —
the retail 1.0.1/1.1 updates are BXDIFF41 OTA patches against a `12S507` base that was
never published. The factory image is armv7 (not armv7k), so its `dyld_shared_cache`
fits our shared region, which is exactly why it boots where later watchOS builds do not.

**What it achieved.** The emulator reaches the real SwitchBoard UI: status bar with
battery, a 2x3 tile grid (GrapeCal, Lucas, Console, ThermalDOE, Reliability,
dtXCaliente), and the `12S12130e` footer. Touch at (62, 210) opens Console and
`Console Ver 1.21` renders — i.e. touch → SwitchBoard → app launch → app's own UI all
work end to end. Memory stays flat over 6+ minutes (SwitchBoard ≈ 12 MB, no panic).

**Six facts that made it work** (each one cost real debugging time):

1. **Jobs live in the dyld cache, not on disk.** launchd 2.0 imports
   `/System/Library/Caches/com.apple.xpcd/xpcd_cache.dylib` (171 jobs) and ignores
   `LaunchDaemons/*.plist`; setting `Disabled=true` on disk does nothing. Prune with
   `watchos/tools/prune_xpcd_jobs.py`.
2. **62 MB RAM forces a job diet.** 25 RunAtLoad daemons leave only 278–353 free pages
   and SwitchBoard gets SIGKILLed at random. The working set is 12 jobs
   (SwitchBoard, hidd.nonui, notifyd, cfprefsd, configd, powerd, mobile.keybagd,
   syslogd, securityd, mediaserverd, mobilegestalt.xpc, factorysupportd) with ~6,600
   free pages. **Do not drop `mediaserverd`**: SwitchBoard waits on
   `AVSystemController`, exits with status 0 and is restarted by KeepAlive.
3. **`hidd.nonui` is the render server.** It registers `com.apple.CARenderServer` and
   `com.apple.iohideventsystem` and is the only process that reads the touch queue.
4. **Device identity must match the image's case-sensitive HFS.** The diagnostics
   plist is named `N28A.plist`, so the boot arg has to be
   `n31_board=N28AAP/Watch1,2` — `N28aAP` yields ENOENT, `SwitchBoardInfo` is never
   found and the tiles collapse to 0x0 (status bar and footer only).
5. **`SwitchBoard-Settings.plist` `CurrentPage` must be ≤ the real page count.**
   Setting it to 3 made launchd abort every two seconds with
   `index 3 beyond bounds [0 .. 0]`.
6. **The framebuffer payload sizes differ per OS.** watchOS 1 `SwapEnd` (selector 5)
   submits 0x13c (316) bytes — the same layout as iOS 8 — and selector 51 (`sin=1`)
   must return success. Both are handled in `IOS7LeoDisplay.cpp`.

**Artifacts.** `xnu_ios_wos1_deploy.bin` (real hardware) and `xnu_ios_wos1_tile.bin`
(emulator, adds `n31_ctl=1` for UART3 touch injection), bootargs:

```
rd=disk0 serial=3 debug=0x144 ios4=0 ios_ver=8 fips_mode=0 n31_nand_rw=1 \
n31_native=1 n31_wq_p80=1 n31_noui=1 n31_board=N28AAP/Watch1,2
```

`watchos/deploy-watchos1.sh` copies the bundle to `/iOS/xnu_ios.bin` and the image to
`/iOS/iOS 8 watch.img` in 500 MiB `dd` waves with `fsync`, verifies SHA-256 of the
whole file, backs up the previous `xnu_ios.bin`, and arms a one-shot autostart marker.

**Known gap.** Injected touch events are consumed by hidd's legacy iOS-7-era HIDLib
queue but never become `IOHIDEventSystem` events (SkankKit asks for
`IOHIDEventSystemClientCopyServices`), which is why SwitchBoard's own tiles do not
react even though the app-level path works. The factory image also has no Carousel
and no SpringBoard — only the SwitchBoard test UI — so the retail honeycomb UI is not
reachable from it.
---

## Architecture Overview

```text
┌───────────────────────────────────────────────────────────────────────┐
│ Mac Host (No iPhone)                                                  │
│  • watchos/tools/sync_music.py     -> Offline .mp3/.m4a/playlist sync │
│  • watchos/tools/usbmux_sync.py    -> Live USBMux/AFC upload          │
│  • watchos/tools/finder_bridge.py  -> Lockdownd(62078)/AFC/ATC bridge │
│  • NanoEmu (-audiodev coreaudio)   -> Real-time Mac speaker output    │
└───────────────────────────────────┬───────────────────────────────────┘
                                    │ USBMux (05ac:1293) / HFS+ / Socket
┌───────────────────────────────────▼───────────────────────────────────┐
│ iPod nano 7G (S5L8740 / N31, 62 MB RAM)                               │
│  • XNU ARMv7k ABI shims (n31_armv7k=1, n31_shim_sctl=1)               │
│  • N31Peripherals + IOAudio2Device -> I2S0/DMA1 -> CLI1599A1 (3.5mm)  │
│  • libn31ui.dylib (caprobe.c)      -> Carousel/App UI + NanoMusic 3.5 │
│  • libn31sync.dylib (n31_sync_shim.c) -> iPod7,1 disguise + USB atc   │
└───────────────────────────────────────────────────────────────────────┘
```

### Key Technical Breakthroughs
1. **ARMv7k Userland on 4 KB XNU**: Added `n31_armv7k=1` syscall marshalling (`proc_info`, `fstat64`, `psynch`, `mremap_encrypted`, `user_sysctlbyname` on syscall 274).
2. **`mediaserverd` `SIGILL` Fix**: `CoreMedia` initialization called `sysctlbyname("hw.model")`; enabling `n31_shim_sctl=1` prevents an empty model string from breaking `MediaToolbox.framework` plist lookup and passing `NULL` to `CFRetain`.
3. **NanoEmu `CLI1599A1` SPI0 Alignment**: Updated `nano7_codec.c` to support XNU's CS-framed polled byte-by-byte SPI0 transfers and chip ID `0x42 0x81`, unlocking `I2S0` DMA → CoreAudio output.
4. **Shared `IOSurface` CPU Compositor**: Without SGX/MBX userland GPU rendering on watchOS 2.1, `caprobe.c` renders `Carousel` and foreground apps into a global `IOSurface` picked up by `IOS7LeoDisplay.cpp` (`NONBLACK-PICK`).
5. **Local `NanoMusic` + 3.5mm Routing**: Swizzles `NMCPlaybackSourceManager -playbackSource` and `NMCAudioRoutingManager -hasPickedVirtualAudioRoute` so `NanoMusic` plays directly from `/private/var/mobile/Media/iTunes_Control/` over 3.5mm headphones without Bluetooth pairing.

---

## Quick Start

### 1. Sync Music into a watchOS 2.1 HFS+ Image (Tier 1)
```sh
python3 watchos/tools/sync_music.py \
  --base w2/wos2.1-ca-npd.hfs \
  --out w2/wos2.1-music.hfs \
  ~/Music/MyPlaylist.m3u
```
Also supports `--mac-playlist "<Name>"` (reads directly from macOS `Music.app`) and `--itunes-xml <Library.xml>`.

### 2. Boot in NanoEmu with Live Mac Audio
```sh
watchos/run/run-emu-ctl.sh demo \
  w2/xnu_ios_wos2_n31audio.bin \
  w2/wos2.1-music.hfs \
  '85:shot,200:quit'
```
Set `NANO7_AUDIO_OUT=output.wav` to capture raw 44.1 kHz s16 stereo PCM alongside live CoreAudio playback.

### 3. Live USBMux / AFC Sync & Finder Bridge (Tier 2)
```sh
# Upload staged music over USBMux / AFC to a connected device
python3 watchos/tools/usbmux_sync.py ~/Music/MyPlaylist/

# Test Tier 2 Finder lockdownd + AFC + AirTraffic (com.apple.atc) handshake
python3 watchos/tools/finder_bridge.py --self-test
```

### 4. Package watchOS 2.1 for a real nano (NanoApps layout)

```sh
# 1) produce the two deployable artifacts
./watchos/package-watchos21.sh --kernel <build-tree>/build/xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel
#    -> dist/watchos-2.1/xnu_watchos.bin     (kernel bundle)
#    -> dist/watchos-2.1/watchOS 2.1.img      (2.5 GB HFS+ root image)
#    -> dist/watchos-2.1/SHA256SUMS

# 2) put the nano in disk mode (05ac:1267) and deploy
./watchos/deploy-watchos21.sh               # defaults to the first /Volumes/* with an iOS/ dir
```

What ends up on the nano:

| path | content |
| --- | --- |
| `/iOS/xnu_watchos.bin` | watchOS 2.1 kernel bundle (`ios_ver=9 n31_armv7k=1 n31_board=N27AAP/Watch1,1 n31_shim_sctl=1`) |
| `/iOS/xnu_ios.bin` | identical copy — the shipped NanoApps loader app (`iOS.nanoapp`) hardcodes this path and prints `Missing /iOS/xnu_ios.bin` without it |
| `/iOS/watchOS 2.1.img` | HFS+ root image: Carousel, 27 apps registered in LaunchServices, the `mediaserverd` job **enabled** (it is what feeds the 3.5 mm/CoreAudio path), plus `/usr/lib/libn31ui.dylib` — the armv7k compositor shim the kernel injects into every `.app` bundle via `DYLD_INSERT_LIBRARIES` |
| `/Apps/.nanoboot_autostart` | autostart marker naming `watchOS 2.1.img` — it is read by the NanoApps loader app (`iOS.nanoapp`), not by the resident firmware, so on a device that does not hand off to the loader you pick the image by hand in the loader UI |

Verified in NanoEmu: the packaged pair boots straight into the 18-icon App Grid
(`run/logs/pkg21.{70,140}.png`) — the same pair is what `dist/` ships. In that run
`mediaserverd(24)` stays alive from 1688K at t=30 s down to 540K at t=180 s with no
`SIGILL`, which is exactly what the bundle's `n31_shim_sctl=1` buys; the job is present
and enabled in the image (the launchd plist has no `Disabled` key).

Known limits on real hardware: the loader's file names are fixed by the compiled
`iOS.nanoapp` binary (its source is upstream NanoApps, not in this tree), so the bundle
is installed under both names instead of a dedicated watchOS loader; the compositor shim
is an unsigned armv7k dylib injected into Apple's binaries, so AMFI behaviour on real
hardware is untested; `/iOS/settings.cfg` is left untouched.
For full engineering notes, memory budgets, and disassembler tools, see [watchos/HANDOFF.md](watchos/HANDOFF.md) and [watchos/README.md](watchos/README.md).

---

## Legal & Exclusion Policy

This repository contains **only original kernel patches, emulator fixes, shims, and tooling**. Proprietary Apple OS images (`.hfs`), `dyld_shared_cache`, `LaunchServices` stores, and compiled binaries are excluded.

## Credits

`watchOS-but-on-iPod-nano` builds upon the foundational work of:
- **[iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano)** — upstream XNU S5L8740 port, DWC2 USBMux, display/touch/audio drivers, and build system.
- **[NanoEmu](https://github.com/tenspav/NanoEmu)** — QEMU-based iPod nano 7G emulator (`I2S0`, `CLI1599A1`, LCD, touch, PMU).
- **[NanoOS](https://github.com/j-w-i/NanoOS)**, **[FreeMyiPod U-Boot](https://github.com/freemyipod/u-boot)**, and **[NanoApps](https://github.com/nfzerox/NanoApps)**.
