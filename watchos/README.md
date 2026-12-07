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
- **`watchos/package-watchos21.sh`**
  - Packs the working watchOS 2.1 state into `dist/watchos-2.1/xnu_watchos.bin` + `dist/watchos-2.1/watchOS 2.1.img` (2.5 GB HFS+ with the armv7k compositor shim and the 27-app LaunchServices store).
- **`watchos/deploy-watchos21.sh`**
  - Disk-mode deployment for a real nano: installs the bundle under `/iOS/xnu_watchos.bin` *and* `/iOS/xnu_ios.bin` (the loader app hardcodes the latter), the image as `/iOS/watchOS 2.1.img`, and arms `/Apps/.nanoboot_autostart`.
- **`watchos/build-shim-armv7k.sh`**
  - Builds the compositor shim (`shims/caprobe.c`) for armv7k. The shim resolves every framework symbol through `dlopen`/`dlsym`, so the same source serves watchOS 2.1 and watchOS 3.0; it needs the project's own `ld64` because Apple's linker dropped `-arch armv7k`.
- **`watchos/screenshots/`**
  - Captured frames used by the top-level README (watchOS 1.0 SwitchBoard, watchOS 2.1 App Grid / Settings / Stopwatch / Alarm / watch face).
- **`watchos/patches/`** & **`watchos/run/`**
  - XNU kernel bringup patches, NanoEmu runner scripts (`run-emu-ctl.sh` with `-audiodev coreaudio,id=snd0`), and `HANDOFF.md` engineering notes.

> **Note**: Proprietary Apple OS images, `dyld_shared_cache`, `LaunchServices` stores, and compiled kernel bundles are intentionally excluded.
