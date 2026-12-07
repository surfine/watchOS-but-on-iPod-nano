# watchOS on iPod nano 7G (N31)

Bringup, audio pipeline, and standalone Mac music sync tooling for running **watchOS 2.1 (13S661)** (and watchOS 1.0 / 3.0 experiments) on the 7th-gen iPod nano (`S5L8740` / `N31`) in **NanoEmu** and on real hardware.

## What's Included

- **`third_party/NanoEmu/emulator/machine/hw/arm/nano7_codec.c`**
  - Added polled byte-by-byte SPI0 transfer support (matching XNU `N31Peripherals.cpp`) and `CLI1599A1` chip ID (`0x42 0x81`) so `N31Audio` + `I2S0` + QEMU `-audiodev coreaudio` play directly through Mac speakers.
- **`watchos/shims/caprobe.c`** (`libn31ui.dylib`)
  - Carousel App Grid, foreground shared `IOSurface` rendering, 5-key hardware button mapping, and `NanoMusic` local-source + 3.5mm audio-route hooks (`NMCPlaybackSourceManager`, `NMCAudioRoutingManager`).
- **`watchos/shims/n31_sync_shim.c`** (`libn31sync.dylib`)
  - Tier 2 device-side `lockdownd.watch` (`MGCopyAnswer` interpose reporting `DeviceClass="iPod"`, `ProductType="iPod7,1"`, `WatchCompanionCapability=false`) and `atc` (`ATLockdownListener("com.apple.atc" / "com.apple.atc2")` + Grappa/FairPlay bypass).
- **`watchos/tools/sync_music.py`**
  - Tier 1 offline & staging sync tool: converts `.mp3` / `.m4a`, `.m3u` / `.m3u8`, Apple Music `Library.xml`, or macOS `Music.app` playlists (with embedded cover art) into `iTunes_Control/` + `MediaLibrary.sqlitedb`.
- **`watchos/tools/usbmux_sync.py`**
  - Uploads staged `iTunes_Control/` to a live device over USBMux / AFC (`afcclient`) and posts `com.apple.mobileipod.librarychanged`.
- **`watchos/tools/finder_bridge.py`**
  - Tier 2 Mac-side `lockdownd` (`62078`) + `AFC` + `AirTraffic` (`com.apple.atc`) protocol bridge and simulator test harness (`--self-test`).
- **`watchos/patches/`** & **`watchos/run/`**
  - XNU kernel bringup patches, NanoEmu runner scripts (`run-emu-ctl.sh` with `-audiodev coreaudio,id=snd0`), and `HANDOFF.md` engineering notes.

> **Note**: Proprietary Apple OS images, `dyld_shared_cache`, `LaunchServices` stores, and compiled kernel bundles are intentionally excluded.
