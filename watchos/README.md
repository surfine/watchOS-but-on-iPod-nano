# watchOS on the iPod nano 7G

Scripts, shims and engineering notes for running watchOS on the 7th-generation iPod nano.

watchOS 2.1 boots on real hardware and draws its app grid on the nano's own screen.
The [project README](../README.md) has the status table, the install steps and the recording.
[HANDOFF.md](HANDOFF.md) has the engineering notes.

![watchOS 2.1 App Grid on the nano's screen](screenshots/real-device-appgrid.jpg)

## What is in here

| Path | What it does |
| --- | --- |
| `shims/caprobe.c` | The compositor shim (`libn31ui.dylib`): Carousel App Grid, a foreground shared IOSurface, 5-key hardware button mapping, and `NanoMusic` local-source plus 3.5 mm audio routing through `NMCPlaybackSourceManager` and `NMCAudioRoutingManager`. |
| `shims/n31_sync_shim.c` | The device-side sync shim (`libn31sync.dylib`): `lockdownd.watch` reports `DeviceClass="iPod"`, `ProductType="iPod7,1"` and `WatchCompanionCapability=false`, and `atc` activates USB sync with a Grappa/FairPlay bypass. |
| `tools/sync_music.py` | Converts `.mp3`, `.m4a`, `.m3u`, `.m3u8`, an Apple Music `Library.xml` or a macOS Music.app playlist into `iTunes_Control/` plus `MediaLibrary.sqlitedb`. |
| `tools/usbmux_sync.py` | Pushes a staged `iTunes_Control/` to a live device over USBMux/AFC and posts `com.apple.mobileipod.librarychanged`. |
| `tools/finder_bridge.py` | Mac-side `lockdownd` (62078) plus AFC plus AirTraffic (`com.apple.atc`) protocol bridge, with a `--self-test` harness. |
| `tools/lock_bundle_cmdline.py` | Locks a kernel bundle's boot arguments so the loader's rewrite cannot strip `n31_armv7k` and the other keys the kernel switches on. |
| `tools/prune_xpcd_jobs.py` | Trims the launchd job list that lives in the dyld cache. |
| `n31/tools/usbscan.py` | Lists the Apple USB product IDs on the bus, so you can tell our kernel (05ac:1293) from mass storage (05ac:1267). |
| `package-watchos21.sh` | Packs the working watchOS 2.1 state into `dist/watchos-2.1/`. |
| `deploy-watchos21.sh`, `deploy-watchos1.sh` | Copy an image and its matching kernel onto a nano in disk mode. |
| `switch-watchos.sh` | Swaps the image and the kernel together and rewrites `/iOS/.autoboot`. |
| `verify-watchos-loop.sh` | Closed-loop check on real hardware: deployed state, physical reboot, boot evidence, injected input, watchdog reset, re-check. |
| `acceptance-2.1.sh` | Nine-check acceptance run against a device that is already running our kernel. |
| `build-shim-armv7k.sh` | Builds the shim for armv7k. The shim resolves every framework symbol through `dlopen`/`dlsym`, so one source serves watchOS 2.1 and 3.0. It needs the project's own `ld64`, because Apple's linker dropped `-arch armv7k`. |
| `patches/` | XNU kernel bringup patches. |
| `run/` | NanoEmu runner scripts (`run-emu-ctl.sh`, with `-audiodev coreaudio,id=snd0`). |
| `screenshots/` | Captured frames, real-device photos and the recording used by the README. |
| `HANDOFF.md` | Engineering notes: every experiment, dead end and measurement. |

## Deployment facts that decide whether it boots

- The loader app reads `/iOS/xnu_ios.bin`. A file named only `xnu_watchos.bin` is inert, so the bundle is installed under both names.
- The device resident reads `/iOS/.autoboot`. The loader app's own marker is `/Apps/.nanoboot_autostart`, and on this unit the resident marker is the one that matters.
- The image on the device is named `iOS 9.img` for watchOS 2.1. The loader lists files named `iOS *.img` and parses `ios_ver` out of the name.
- Holding Home or Volume+ while booting skips Auto-Boot and lands in the nano's own SwitchBoard system.
- The deployed kernel has to be the cmdline-locked build. The deploy scripts lock it for you.
- The USB screen grab reads `gN31ActiveFbPhys`, which lags behind the panel on real hardware. Screen evidence has to come from a camera.
- The loader and resident source is upstream NanoApps, present under `third_party/NanoApps/` (not tracked by git). `apps/ios/ios.c` holds the image listing and `ios_ver` rules, `system/silver_resident/silver_resident.c` holds the Auto-Boot path.

## Not included

Proprietary Apple OS images, `dyld_shared_cache`, LaunchServices stores and compiled kernel bundles are excluded from this repository.
