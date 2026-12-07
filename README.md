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
| **watchOS 2.1 (13S661)** | **Working in NanoEmu** | Watch faces, App Grid, Settings, Stopwatch, Alarm, 3.5mm/CoreAudio PCM playback, offline & USBMux sync tooling |
| **watchOS 1.0 (12S12130e SwitchBoard)** | **Working in NanoEmu** | Full SwitchBoard UI & touch (`deploy-watchos1.sh` ready for real hardware) |
| **watchOS 3.0 (14S281a InternalUI)** | **Experimental** | `launchd`, `backboardd`, and `Carousel` boot; framebuffer & memory tuning WIP |
| **Lightning Audio (USB Host / UAC)** | Planned | Phase 3 (current phase focuses on 3.5mm jack + Mac CoreAudio output) |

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

For full engineering notes, memory budgets, and disassembler tools, see [watchos/HANDOFF.md](watchos/HANDOFF.md) and [watchos/README.md](watchos/README.md).

---

## Legal & Exclusion Policy

This repository contains **only original kernel patches, emulator fixes, shims, and tooling**. Proprietary Apple OS images (`.hfs`), `dyld_shared_cache`, `LaunchServices` stores, and compiled binaries are excluded.

## Credits

`watchOS-but-on-iPod-nano` builds upon the foundational work of:
- **[iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano)** — upstream XNU S5L8740 port, DWC2 USBMux, display/touch/audio drivers, and build system.
- **[NanoEmu](https://github.com/tenspav/NanoEmu)** — QEMU-based iPod nano 7G emulator (`I2S0`, `CLI1599A1`, LCD, touch, PMU).
- **[NanoOS](https://github.com/j-w-i/NanoOS)**, **[FreeMyiPod U-Boot](https://github.com/freemyipod/u-boot)**, and **[NanoApps](https://github.com/nfzerox/NanoApps)**.
