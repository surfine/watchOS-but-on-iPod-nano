# watchOS on the iPod nano 7G

English | [正體中文](README.zh-TW.md)

<img src="watchos/screenshots/social-preview.jpg" width="100%" alt="iPod nano running watchOS">

<sub>Product image © Apple. Screens are real captures of watchOS 2.1 and 2.2.2.</sub>

A seventh-generation iPod nano can run Apple’s watchOS without a paired iPhone. We want a pocket watch that can play an album on the walk home, leaving you alone with your thoughts.

**Follow [watchOS 2.2.2](../../releases/tag/watchos-2.2.2) for the latest work.** You can try it on a Mac with [NanoEmu](https://github.com/tenspav/NanoEmu). Version 2.1 stays on the X-Large face. In 2.2.2 you can switch faces, watch video backgrounds and explore an App Grid laid out for the nano’s tall display.

2.2.2 boots on a real nano now, but it is slow. There is no prebuilt image yet; polish comes first. Hardware evidence: [the Hermès face](https://x.com/incenselamps/status/2132392161748639962) and [the Low Power popup](https://x.com/incenselamps/status/2132420525398081691). [Watch 2.1 run on a real nano](watchos/screenshots/watchos21-real-device.mp4). If you use your iPod for music every day, keep its original system for now.

<p>
  <img src="watchos/screenshots/hardware/hermes-face.jpg" width="320" alt="Hermès face on a real nano">
  <img src="watchos/screenshots/hardware/low-power.jpg" width="240" alt="Low Power popup on a real nano">
</p>

The Hermès face and the Low Power popup on a real nano, December 2026.

[Try it on a Mac](#try-222-on-a-mac) · [Screenshots](#222-in-nanoemu) · [What daily use requires](ROADMAP.md)

## 2.2.2 in NanoEmu

These native 240 × 432 captures span several runs. Some show experiments that you may not be able to reproduce with the public test release.

<p>
  <img src="watchos/screenshots/watchos222/boot.png" width="138" alt="Boot logo">
  <img src="watchos/screenshots/watchos222/app-appgrid.png" width="138" alt="App Grid">
  <img src="watchos/screenshots/watchos222/face-01-utility.png" width="138" alt="Default Utility face">
</p>

Boot logo, App Grid, Default Utility face.

### All 14 face choices

<p>
  <img src="watchos/screenshots/watchos222/face-02-modular.png" width="138" alt="Modular">
  <img src="watchos/screenshots/watchos222/face-03-simple.png" width="138" alt="Simple">
  <img src="watchos/screenshots/watchos222/face-07-color.png" width="138" alt="Color">
  <img src="watchos/screenshots/watchos222/face-13-xlarge.png" width="138" alt="X-Large">
  <img src="watchos/screenshots/watchos222/face-14-hermes.png" width="138" alt="Hermès">
</p>

Modular, Simple, Color, X-Large, Hermès.

<p>
  <img src="watchos/screenshots/watchos222/face-11-chronograph.png" width="138" alt="Chronograph">
  <img src="watchos/screenshots/watchos222/face-10-solar.png" width="138" alt="Solar">
  <img src="watchos/screenshots/watchos222/sun.png" width="138" alt="Sun near the horizon">
  <img src="watchos/screenshots/watchos222/face-06-astronomy.png" width="138" alt="Astronomy">
  <img src="watchos/screenshots/watchos222/globe.png" width="138" alt="Earth close-up">
</p>

Chronograph, Solar, Sun near the horizon, Astronomy, Earth close-up.

<p>
  <img src="watchos/screenshots/watchos222/face-04-motion.png" width="138" alt="Early Motion with time only">
  <img src="watchos/screenshots/motion-butterfly.png" width="138" alt="Butterfly on Motion">
  <img src="watchos/screenshots/watchos222/face-05-timelapse-switcher.png" width="138" alt="Time-Lapse preview">
  <img src="watchos/screenshots/timelapse-lake.png" width="138" alt="Lake at dusk">
  <img src="watchos/screenshots/watchos222-face-timelapse.png" width="138" alt="Lake in daylight">
</p>

Early Motion with time only, Butterfly on Motion, Time-Lapse preview, Lake at dusk, Lake in daylight.

Motion and Time-Lapse play H.264 video. The player crops the sides to fill the display without stretching the image.

<p>
  <img src="watchos/screenshots/watchos222/face-12-mickey-switcher.png" width="138" alt="Mickey preview">
  <img src="watchos/screenshots/watchos222/mickey.png" width="138" alt="Mickey full screen">
  <img src="watchos/screenshots/watchos222/album.png" width="138" alt="Photo Album">
  <img src="watchos/screenshots/watchos222/photo.png" width="138" alt="Photo">
  <img src="watchos/screenshots/watchos222/face-08-09-photos-empty.png" width="138" alt="Prompt when no photos are available">
</p>

Mickey preview, Mickey full screen, Photo Album, Photo, Prompt when no photos are available.

### Timing and alarms

<p>
  <img src="watchos/screenshots/watchos222/stopwatch.png" width="138" alt="Analog stopwatch">
  <img src="watchos/screenshots/watchos222/stopwatch-styles.png" width="138" alt="Stopwatch styles">
  <img src="watchos/screenshots/watchos222/timer.png" width="138" alt="Timer controls">
  <img src="watchos/screenshots/watchos222/alarm.png" width="138" alt="Alarm list">
</p>

Analog stopwatch, Stopwatch styles, Timer controls, Alarm list.

The release candidate opens Timer and Alarm. We still need to add an alarm from the list and check both alerts with the display asleep.

<p>
  <img src="watchos/screenshots/watchos222/app-worldclock.png" width="138" alt="Empty World Clock">
  <img src="watchos/screenshots/watchos222/cities.png" width="138" alt="City list">
  <img src="watchos/screenshots/watchos222/tokyo.png" width="138" alt="Sunrise and sunset in Tokyo">
</p>

Empty World Clock, City list, Sunrise and sunset in Tokyo.

The list depends on the data in the test image. Tapping Tokyo opens a map and the local time.

### Music and headphones

<p>
  <img src="watchos/screenshots/watchos222/app-music.png" width="138" alt="Music menu">
  <img src="watchos/screenshots/music-cold-start.png" width="138" alt="Menu after a cold start in the experimental build">
</p>

Music menu, Menu after a cold start in the experimental build.

A Mac tool writes songs and playlists into the image. Finder sync is experimental. On December 14, 2026, two cold starts of Music took about 140 and 143 seconds to reach the menu. When the system preloaded Music in another test, opening it timed out.

NanoEmu recorded WAV and AAC tones at the 3.5 mm output at about 440 Hz and 665 Hz respectively. A separate kernel handles virtual Lightning EarPods volume controls and pauses playback on unplug. The next test is to pick a song from the library and hear the next track start automatically.

### Calendar, Photos and Activity

<p>
  <img src="watchos/screenshots/watchos222/calendar-loading.png" width="138" alt="Fetching events">
  <img src="watchos/screenshots/watchos222/app-calendar.png" width="138" alt="Empty week">
  <img src="watchos/screenshots/watchos222/app-photos.png" width="138" alt="No photos">
  <img src="watchos/screenshots/watchos222/activity-loading.png" width="138" alt="Activity loading">
</p>

Fetching events, Empty week, No photos, Activity loading.

Activity reached the spinner and timed out before showing any data.

### Settings and Bluetooth

<p>
  <img src="watchos/screenshots/watchos222/app-settings.png" width="138" alt="Settings">
  <img src="watchos/screenshots/watchos222/settings-scroll.png" width="138" alt="After scrolling with the buttons">
  <img src="watchos/screenshots/watchos222/app-settings-general.png" width="138" alt="General">
  <img src="watchos/screenshots/watchos222/app-settings-reduce-motion.png" width="138" alt="Reduce Motion">
  <img src="watchos/screenshots/watchos222/app-settings-nightstand.png" width="138" alt="Nightstand Mode">
</p>

Settings, After scrolling with the buttons, General, Reduce Motion, Nightstand Mode.

<p>
  <img src="watchos/screenshots/watchos222/airplane.png" width="138" alt="Airplane Mode">
  <img src="watchos/screenshots/watchos222/bluetooth-off.png" width="138" alt="Bluetooth off">
  <img src="watchos/screenshots/watchos222/scan.png" width="138" alt="NanoPad detected">
  <img src="watchos/screenshots/watchos222/forget.png" width="138" alt="Forget Device option">
  <img src="watchos/screenshots/watchos222/disconnected.png" width="138" alt="Not connected">
  <img src="watchos/screenshots/watchos222/pairing-error.png" width="138" alt="Connection error">
</p>

Airplane Mode, Bluetooth off, NanoPad detected, Forget Device option, Not connected, Connection error.

NanoPad is a virtual test device. Bluetooth audio playback and internet tethering remain unverified.

Earlier runs show [Astronomy](watchos/screenshots/watchos222-face-astronomy.png), [Modular](watchos/screenshots/watchos222-face-modular.png), [Photos](watchos/screenshots/watchos222-face-photos.png) and [General settings](watchos/screenshots/watchos222-settings-general.png).

## Try 2.2.2 on a Mac

You need Python 3 and about 8 GB of free space. Download the source from the main branch and three files from the [test release](../../releases/tag/watchos-2.2.2). Put `xnu_watchos.bin`, `libn31ui.dylib` and `libn31bb.dylib` in `~/Downloads`. If your early download lacked `libn31bb.dylib`, get it and rebuild the image to avoid a black screen.

Extract the source to a path without spaces or colons. Run these commands from its root. The script downloads and verifies the system update from Apple.

```sh
brew install ninja pkg-config glib pixman ffmpeg
watchos/rebuild-watchos222.sh --shim ~/Downloads/libn31ui.dylib --out ~/watchos-2.2.2
cp ~/Downloads/xnu_watchos.bin ~/watchos-2.2.2/
third_party/NanoEmu/emulator/build.sh
watchos/run/run-emu-window.sh ~/watchos-2.2.2/xnu_watchos.bin ~/watchos-2.2.2/"watchOS 2.2.2.img"
```

The first boot runs watchOS's data migration. In NanoEmu it takes about four minutes to reach the face (the data migrator finishes around 165 s, Carousel around 240 s); later boots are faster. After that first boot, run `watchos/park-after-migration.sh ~/watchos-2.2.2/"watchOS 2.2.2.img"` once: it parks healthd, healthlited and identityservicesd, which only the migration needs. With them running, NanoMusic's launch misses the Carousel transaction watchdog; with them parked it opens its menu (verified in NanoEmu).

Click to tap. Press and hold the face, swipe sideways and select a face. If the first press doesn’t register, release and try again. Press `⌘E` to save a screenshot.

| NanoEmu | nano button | Action |
|---|---|---|
| `h` | Home | Press the crown |
| `=` / `-` | Volume Up / Down | Turn the crown to scroll a list or zoom the App Grid |
| Space | Play/Pause | Go back |
| `p` | Power | Sleep or wake |

The launcher uses a temporary copy of the image. Changes won’t persist after you close the window.

## Other versions

<details>
<summary>Earlier builds and videos</summary>

### watchOS 2.2 and 2.2.1

<p>
  <img src="watchos/screenshots/watchos22-appgrid.png" width="160" alt="watchOS 2.2 App Grid">
  <img src="watchos/screenshots/watchos221-settings.png" width="160" alt="watchOS 2.2.1 Settings">
  <img src="watchos/screenshots/watchos221-stopwatch.png" width="160" alt="watchOS 2.2.1 Stopwatch">
  <img src="watchos/screenshots/watchos221-alarm.png" width="160" alt="watchOS 2.2.1 Alarm">
</p>

App Grid in 2.2, followed by Settings, Stopwatch and Alarm in 2.2.1.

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

### watchOS 1.0 NonUI builds

<p>
  <img src="watchos/screenshots/watchos1-switchboard.png" width="160" alt="watchOS 1.0 SwitchBoard">
  <img src="watchos/screenshots/watchos1-console.png" width="160" alt="watchOS 1.0 Console app">
  <img src="watchos/screenshots/sightglass-12s34501f.png" width="160" alt="Sightglass on build 12S34501f">
</p>

SwitchBoard and its Console app on 12S12130e, and Sightglass on 12S34501f.

### Video

- [A real nano running SwitchBoard and watchOS 2.1, on X](https://x.com/incenselamps/status/2130089286968156387)

- [The same build in NanoEmu](watchos/screenshots/watchos21-emulator.mp4)

</details>

<details>
<summary>Install watchOS 2.1 on hardware or switch to a 1.0 factory build</summary>

These steps install 2.1. Back up your nano first.

You need:

- An iPod nano 7th generation with [NanoApps](https://github.com/nfzerox/NanoApps#download-and-install-nanoapps) installed.
- A Mac with Python 3, about 6 GB of free space, and a Lightning cable.
- [ipsw](https://github.com/blacktop/ipsw): `brew install blacktop/tap/ipsw`

Then:

1. From the [watchOS 2.1 release](../../releases/tag/watchos-2.1), download `xnu_watchos.bin`, `libn31ui.dylib` and the source code.
2. Make the system image. In the top folder of the source code, run:

   ```sh
   watchos/rebuild-watchos21.sh --shim ~/Downloads/libn31ui.dylib --out ~/watchos-2.1
   ```

   The script downloads watchOS 2.1 from Apple (925 MB), checks it, and writes `watchOS 2.1.img` to `~/watchos-2.1`.
3. Move `xnu_watchos.bin` into `~/watchos-2.1`.
4. Put the nano in disk mode: wake it to the Apple logo, then hold Volume Up and Volume Down together until it mounts on your Mac.
5. Copy watchOS to the nano:

   ```sh
   DIST=~/watchos-2.1 watchos/deploy-watchos21.sh
   ```

6. Eject the nano, then turn it off and on again with the Power button alone.

The first start takes longer than later ones, because watchOS builds its list of apps.

The two watchOS 1.0 NonUI builds install the same way from their own releases. Their scripts start from your own copy of 12S12130e (`patch-watchos1.sh`) or 12S34501f (`patch-sightglass.sh`), and each release lists the file it expects.

If Auto-Boot does not start watchOS, open the iOS app on the nano and pick the image by hand.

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

</details>

## Technical overview

This independent derivative builds on [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) and its display, touch and audio drivers. We mapped crown gestures to buttons and adapted watch faces to the tall screen. We hope to share reusable fixes and reproducible test cases upstream.

The nano has 64 MB of memory. The kernel uses LZ4 to compress idle pages. The [2.2.2 build script](watchos/rebuild-watchos222.sh) disables iPhone-dependent apps such as Messages, Mail and Maps.

The nano can sense how long you press, but not how hard. When watchOS learns that Force Touch is unavailable, it uses its own long-press gesture. Tap to wake the screen. It stays lit for 70 seconds after the last touch.

The kernel is an ARM XNU port for the nano’s S5L8740 chip. watchOS 2 and later are built for the armv7k ABI. Behind the `n31_armv7k=1` boot argument, the kernel converts the system calls whose layout differs on armv7k. Memory compression is in [n31_zpager.c](xnu/osfmk/vm/n31_zpager.c).

The CPU draws the screen. The kernel loads a small library, [caprobe.c](watchos/shims/caprobe.c), into every app. It draws Carousel and the app in front into one shared surface, which the [display driver](xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7LeoDisplay.cpp) shows. The button mapping, the Force Touch report and the code for local playback in the Music app are in the same library.

The OpenGL ES 2.0 that watch faces need is [ngl.c](watchos/nanogles/sw/ngl.c), which takes the place of Apple's inside Carousel. Its own [GLSL compiler](watchos/nanogles/sw/ngsl.c) handles shaders, and [ngsl_aotgen.c](watchos/nanogles/tools/ngsl_aotgen.c) can turn them into C code on the Mac ahead of time. Depth and stencil buffers get memory only when a draw uses them, which is how it fits in the nano's memory.

[sync_music.py](watchos/tools/sync_music.py) writes the image. [usbmux_sync.py](watchos/tools/usbmux_sync.py) handles USB transfers. For experimental Finder sync, [n31_sync_shim.c](watchos/shims/n31_sync_shim.c) answers device queries and [finder_bridge.py](watchos/tools/finder_bridge.py) translates the protocol on the Mac.

Both 1.0 factory builds launch diagnostics. The armv7 build `12S12130e` starts SwitchBoard. Build `12S34501f` also includes Sightglass, which uses [a stand-in for a missing audio service](watchos/shims/sg_avstub.c). [BetaWiki](https://betawiki.net/wiki/WatchOS_1) has photos of early prototypes.

Three side projects live in their own folders:

- [watchos/nanovm/](watchos/nanovm/) measures where the nano 7's memory goes and tries changes to the compressed-memory pager. None of its patches is in the default kernel yet.
- [watchos/nanobridge/](watchos/nanobridge/) holds precompiled shaders, repeatable baseline runs, and the first kernel work for watchOS 4.3.2. Its page-table patch is now in the default 2.2.2 kernel.
- [watchos/nanotranslate/](watchos/nanotranslate/) translates watchOS code ahead of time for the older iPod nano 6, whose CPU cannot run it directly. It is experimental, paused, and has never run on a real iPod.

[Scripts and deployment notes](watchos/README.md)

## Building from source

### Build watchOS 2.1 for a real nano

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

Build NanoEmu first with `third_party/NanoEmu/emulator/build.sh`. Keep the source folder in a path with no spaces or colons: QEMU's build cannot handle either, and the script stops if it finds one.

```sh
watchos/run/run-emu-ctl.sh demo \
  w2/xnu_ios_wos2_n31audio.bin \
  w2/wos2.1-music.hfs \
  '85:shot,200:quit'
```

Set `NANO7_AUDIO_OUT=output.wav` to also save the sound as raw 44.1 kHz 16-bit stereo PCM.

### Lightning EarPods in NanoEmu (off by default)

Choose Lightning EarPods in the NanoEmu menu to connect or disconnect them, or start with `NANO7_LIGHTNING=earpods`. The remote changes headphone gain without moving the watchOS volume indicator. The nano’s own buttons still turn the crown.

This needs a kernel built with patches 0038, 0050, 0051 and 0052 in that order, booted with `n31_adsp=1 n31_lightning=1`:

```sh
P=$PWD/watchos/patches
N31_EXTRA_PATCHES="$P/0038-n31-avc-engine.patch:$P/0050-n31-adsp-driver.patch:$P/0051-n31-lightning-earpods.patch:$P/0052-n31-mikey-volume-bypass-crown.patch" \
N31_BOOTARGS_EXTRA="n31_adsp=1 n31_lightning=1" N31_KOUT=$PWD/xnu_earpods.bin \
  bash watchos/rebuild/21-build-kernel-all.sh
```

The public test kernel lacks this feature. Only mono output has been verified with virtual EarPods.

### Copy music over USB and sync from Finder

```sh
# Copy prepared music to a connected nano over USB
python3 watchos/tools/usbmux_sync.py ~/Music/MyPlaylist/

# Test the Finder sync handshake
python3 watchos/tools/finder_bridge.py --self-test
```

### Check watchOS 2.1 on a real nano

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
