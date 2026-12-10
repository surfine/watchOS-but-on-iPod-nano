# watchOS on the iPod nano 7G

English | [正體中文](README.zh-TW.md)

**The thinnest watchOS device: 5.4 mm.**

watchOS on the iPod nano 7th generation turns the nano into a standalone watch. It runs Apple's own watchOS on the nano's 240×432 screen, with no iPhone to pair. watchOS 2.1 and two watchOS 1.0 NonUI builds, Apple's internal factory firmware, run on a real nano. watchOS 2.2, 2.2.1 and 2.2.2 run in the [NanoEmu](https://github.com/tenspav/NanoEmu) emulator.

This project is an independent derivative of [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano).

## What it does

- Runs the watchOS Carousel: watch faces, the App Grid, switching between apps, and Apple's own Settings, Stopwatch, Alarm, Calendar and Music apps.
- Maps the nano's five buttons to the watch's controls. Home presses the crown, Volume Up and Volume Down turn it, Play/Pause goes back, and Power sleeps and wakes.
- Plays music through the 3.5 mm headphone jack.
- Syncs music from a Mac with no iPhone. You can copy songs and playlists straight into the disk image, or let Finder sync the nano like an iPod.

## Screenshots

All screenshots below are from NanoEmu at the nano's native 240×432.

### watchOS 2.1

<p>
  <img src="watchos/screenshots/watchos21-appgrid.png" width="160" alt="watchOS 2.1 App Grid">
  <img src="watchos/screenshots/watchos21-watchface.png" width="160" alt="watchOS 2.1 X-Large watch face">
  <img src="watchos/screenshots/watchos21-settings.png" width="160" alt="watchOS 2.1 Settings">
  <img src="watchos/screenshots/watchos21-settings-scroll.png" width="160" alt="watchOS 2.1 Settings scrolled with the crown">
</p>
<p>
  <img src="watchos/screenshots/watchos21-settings-general.png" width="160" alt="watchOS 2.1 Settings, General">
  <img src="watchos/screenshots/watchos21-stopwatch.png" width="160" alt="watchOS 2.1 Stopwatch">
  <img src="watchos/screenshots/watchos21-alarm.png" width="160" alt="watchOS 2.1 Alarm">
</p>

App Grid, X-Large face, Settings, Settings scrolled with the crown, General, Stopwatch and Alarm.

### watchOS 2.2, 2.2.1 and 2.2.2

<p>
  <img src="watchos/screenshots/watchos22-appgrid.png" width="160" alt="watchOS 2.2 App Grid">
  <img src="watchos/screenshots/watchos221-settings.png" width="160" alt="watchOS 2.2.1 Settings">
  <img src="watchos/screenshots/watchos221-stopwatch.png" width="160" alt="watchOS 2.2.1 Stopwatch">
  <img src="watchos/screenshots/watchos221-alarm.png" width="160" alt="watchOS 2.2.1 Alarm">
  <img src="watchos/screenshots/watchos222-settings-general.png" width="160" alt="watchOS 2.2.2 Settings, General">
</p>

The 2.2 App Grid, 2.2.1 Settings, Stopwatch and Alarm, and 2.2.2 Settings, General. Apps that need an iPhone, such as Messages, Mail, Maps and Weather, are left out of these images to save memory.

### watchOS 2.2.2 watch faces

<p>
  <img src="watchos/screenshots/watchos222-face-modular.png" width="160" alt="watchOS 2.2.2 Modular face">
  <img src="watchos/screenshots/watchos222-face-timelapse.png" width="160" alt="watchOS 2.2.2 Time-Lapse face">
  <img src="watchos/screenshots/watchos222-face-astronomy.png" width="160" alt="watchOS 2.2.2 Astronomy face">
  <img src="watchos/screenshots/watchos222-face-photos.png" width="160" alt="watchOS 2.2.2 Photos face">
</p>

Modular, Time-Lapse, Astronomy and Photos. Photos shows its empty state because no iPhone has synced an album.

### watchOS 1.0 NonUI builds

<p>
  <img src="watchos/screenshots/watchos1-switchboard.png" width="160" alt="watchOS 1.0 SwitchBoard">
  <img src="watchos/screenshots/watchos1-console.png" width="160" alt="watchOS 1.0 Console app">
  <img src="watchos/screenshots/sightglass-12s34501f.png" width="160" alt="Sightglass on build 12S34501f">
</p>

SwitchBoard and its Console app on 12S12130e, and Sightglass on 12S34501f.

### Video

- [A real nano running SwitchBoard and watchOS 2.1, on X](https://x.com/incenselamps/status/2130089286968156387)
- [A real nano running watchOS 2.1](watchos/screenshots/watchos21-real-device.mp4)
- [The same build in NanoEmu](watchos/screenshots/watchos21-emulator.mp4)

## Supported builds

| Build | Real nano 7G | NanoEmu |
| --- | --- | --- |
| watchOS 2.1 (13S661) | Works | Works |
| watchOS 1.0 NonUI 12S12130e (SwitchBoard) | Works | Works |
| watchOS 1.0 NonUI 12S34501f (Sightglass) | Works | Works |
| watchOS 2.2 (13V144) | Not tested | Works |
| watchOS 2.2.1 (13V420) | Not tested | Works |
| watchOS 2.2.2 (13V604) | Not tested | Works, including watch faces. Starts on the App Grid |

## Installing watchOS on your iPod nano

This project does not ship any Apple software. You make the watchOS 2.1 system image on your own Mac from Apple's restore file, and the release gives you the parts that are ours.

You need:

- An iPod nano 7th generation with [NanoApps](https://github.com/nfzerox/NanoApps#download-and-install-nanoapps) installed.
- A Mac with Python 3, about 6 GB of free space, and a Lightning cable.
- [ipsw](https://github.com/blacktop/ipsw): `brew install blacktop/tap/ipsw`

Then:

1. From the [latest release](../../releases/latest), download `xnu_watchos.bin`, `libn31ui.dylib` and the source code.
2. Make the system image. In the `watchos` folder of the source code, run:

   ```sh
   ./rebuild-watchos21.sh --shim ~/Downloads/libn31ui.dylib --out ~/watchos-2.1
   ```

   The script downloads watchOS 2.1 from Apple (925 MB), checks it, and writes `watchOS 2.1.img` to `~/watchos-2.1`.
3. Move `xnu_watchos.bin` into `~/watchos-2.1`.
4. Put the nano in disk mode: wake it to the Apple logo, then hold Volume Up and Volume Down together until it mounts on your Mac.
5. Copy watchOS to the nano:

   ```sh
   DIST=~/watchos-2.1 ./deploy-watchos21.sh
   ```

6. Eject the nano, then turn it off and on again with the Power button alone.

The first start takes longer than later ones, because watchOS builds its list of apps.

The two watchOS 1.0 NonUI builds install the same way from their own releases. Their scripts start from your own copy of 12S12130e (`patch-watchos1.sh`) or 12S34501f (`patch-sightglass.sh`), and each release lists the file it expects.

If Auto-Boot does not start watchOS, open the iOS app on the nano and pick the image by hand.

## Frequently asked questions

### Which version should I install?

watchOS 2.1. It is the version with the full watch interface that has been tested on a real nano. The watchOS 1.0 NonUI builds are Apple's factory firmware and only have test apps.

### Can I keep watchOS 1.0 and 2.1 on the nano at the same time?

Yes. Copy both, then switch with:

```sh
./watchos/switch-watchos.sh 1.0    # or 2.1
```

The script changes the image and the kernel together. Always change them together: the nano's loader reads one kernel file, `/iOS/xnu_ios.bin`, for every image.

### How long does it take to start?

A few minutes. The screen stays dark while Carousel and its services start. An optional CPU overclock to 684 MHz cuts about 30 to 40 seconds. To turn it on, add `n31_cpu_mhz=684` to the kernel's boot arguments with `watchos/tools/lock_bundle_cmdline.py --set n31_cpu_mhz=684`.

### The nano starts its usual iPod system instead of watchOS. What should I check?

- Do not hold Home or Volume Up while the nano starts. Holding them skips Auto-Boot.
- Make sure the file `/iOS/.autoboot` is on the nano. The copy scripts create it, and holding Home, Volume Up or Volume Down at power-on can delete it.
- Make sure you used the kernel from the copy scripts. The nano's loader rewrites some boot arguments before it starts the kernel, and the scripts lock the ones watchOS needs.

### How do I change watch faces, or use Force Touch?

With a long press. The nano's screen does not sense pressure, so long press takes Force Touch's place everywhere, the way Haptic Touch replaced 3D Touch on the iPhone. The nano tells watchOS that its screen has no Force Touch, and watchOS switches to its own long-press path for the face switcher and app menus. Long press arrives on watchOS 2.2.2 first; until then, watchOS 2.1 stays on the X-Large face.

## Known limits

- The face switcher and Force Touch menus, such as Add Alarm, open with long press, which is still being finished.
- watchOS 2.2.2 starts on the App Grid, not on the clock face.
- Apps that need an iPhone, such as Messages, Mail and Maps, do not work.
- A few apps close right after they open.
- watchOS 3.0 and 4.3.2 do not reach their interface.
- Lightning audio is not supported. Use the 3.5 mm jack.

## Contributing

All contributions are welcome. You do not need an iPod to start: NanoEmu runs every build on a Mac. Good places to start:

- Start watchOS 2.2.2 on the clock face.
- Finish long press in place of Force Touch, for the face switcher and app menus.
- Shorten the dark screen at startup.
- Measure and improve frame rate and touch response.
- Find out why some apps close right after they open.
- Get watchOS 3.0 and 4.3.2 to their interface.
- Play sound through Lightning headphones (USB Audio Class).

The scripts, shims and deployment details are described in [watchos/README.md](watchos/README.md).

## Technical overview

watchOS on iPod nano uses the [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) kernel, an ARM XNU adapted to the nano's S5L8740 chip, and stretches it to run watchOS. watchOS 2 and later are built for the armv7k ABI, so the kernel converts the system calls whose layout differs on armv7k, behind the `n31_armv7k=1` boot argument. With only 64 MB of RAM, the kernel compresses memory with [LZ4](xnu/osfmk/vm/n31_zpager.c), and each watchOS image runs only the daemons the nano can use.

The nano's GPU has no driver that watchOS can use, so drawing happens on the CPU. A small library that the kernel loads into every app, [caprobe.c](watchos/shims/caprobe.c), draws Carousel and the app in front into one shared surface, and the [display driver](xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7LeoDisplay.cpp) shows it. The same library maps the nano's buttons to the crown and the side button, and points the Music app at local songs and the headphone jack. Watch faces that need OpenGL ES 2.0 draw through a [software OpenGL ES 2.0](watchos/nanogles/sw/ngl.c) with its own [GLSL compiler](watchos/nanogles/sw/ngsl.c), which takes the place of Apple's inside Carousel. It fits in the nano's memory because it gives depth and stencil buffers memory only when a draw uses them. Long press uses watchOS's own path for screens without Force Touch: the same library reports that the nano's screen has none.

Music sync has two parts. On the Mac, [sync_music.py](watchos/tools/sync_music.py) writes songs and playlists into the disk image, and [usbmux_sync.py](watchos/tools/usbmux_sync.py) copies them over USB. For Finder sync, [n31_sync_shim.c](watchos/shims/n31_sync_shim.c) makes the nano answer as an iPod, and [finder_bridge.py](watchos/tools/finder_bridge.py) translates the sync protocol on the Mac.

Both watchOS 1.0 builds are NonUI builds: the factory firmware Apple uses for engineering and production tests. Instead of the watch interface, they open a launcher for test apps. `12S12130e` opens SwitchBoard, the launcher of Apple's NonUI builds. It is built for armv7, not armv7k, which is why it was the first watch system to start on the nano. `12S34501f` opens Sightglass, Apple's diagnostics launcher, whose interface suits a watch screen better than SwitchBoard's. Sightglass lists test apps and scripts, and can restart the device or keep the display on. `12S12130e` does not contain Sightglass; `12S34501f` has both launchers. On the nano, Sightglass runs with [a small stand-in](watchos/shims/sg_avstub.c) for an audio service the nano does not have. [BetaWiki](https://betawiki.net/wiki/WatchOS_1) lists `12S12130e` as the earliest known watchOS build, seen on a December 2013 Apple Watch prototype, and its photos of `12S34500n` show Sightglass as well.

## Building from source

### Build the files for a real nano

```sh
./watchos/package-watchos21.sh --kernel <build-tree>/build/xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel
```

This makes `dist/watchos-2.1/xnu_watchos.bin` (the kernel), `dist/watchos-2.1/watchOS 2.1.img` (a 2.5 GB disk image) and `dist/watchos-2.1/SHA256SUMS`. Then copy them with `./watchos/deploy-watchos21.sh`.

### Put music into a disk image

```sh
python3 watchos/tools/sync_music.py \
  --base w2/wos2.1-ca-npd.hfs \
  --out w2/wos2.1-music.hfs \
  ~/Music/MyPlaylist.m3u
```

It also takes `--mac-playlist "<Name>"`, read from the macOS Music app, and `--itunes-xml <Library.xml>`.

### Run it in NanoEmu with sound on the Mac

```sh
watchos/run/run-emu-ctl.sh demo \
  w2/xnu_ios_wos2_n31audio.bin \
  w2/wos2.1-music.hfs \
  '85:shot,200:quit'
```

Set `NANO7_AUDIO_OUT=output.wav` to also save the sound as raw 44.1 kHz 16-bit stereo PCM.

### Copy music over USB and sync from Finder

```sh
# Copy prepared music to a connected nano over USB
python3 watchos/tools/usbmux_sync.py ~/Music/MyPlaylist/

# Test the Finder sync handshake
python3 watchos/tools/finder_bridge.py --self-test
```

### Check a real nano

```sh
watchos/acceptance-2.1.sh
```

Run this while the nano runs watchOS 2.1. It checks the boot arguments, the running services, the screen, touch, and a restart over USB.

## Legal

This repository contains only original kernel patches, emulator fixes, shims and tools. Apple's OS images, shared library caches, LaunchServices databases and compiled binaries are not included.

## Credits

This project builds on the work of:

- [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano): the XNU port to the nano's S5L8740 chip, USBMux, the display, touch and audio drivers, and the build system.
- [NanoEmu](https://github.com/tenspav/NanoEmu): the QEMU-based iPod nano 7G emulator.
- [NanoOS](https://github.com/j-w-i/NanoOS), [FreeMyiPod U-Boot](https://github.com/freemyipod/u-boot) and [NanoApps](https://github.com/nfzerox/NanoApps).
