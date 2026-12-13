# watchOS on the iPod nano 7G

English | [正體中文](README.zh-TW.md)

<img src="watchos/screenshots/social-preview.jpg" width="100%" alt="iPod nano running watchOS">

<sub>Product image © Apple. Screens are real captures of watchOS 2.1 and 2.2.2.</sub>

**The thinnest watchOS device: 5.4 mm.**

The 7th-generation iPod nano has a 240×432 touch screen, five buttons and 64 MB of RAM. This project runs Apple's own watchOS on it, with no iPhone to pair. It does not have to be worn on a wrist, either: held in the hand, it is a pocket watch. watchOS 2.1 and two watchOS 1.0 NonUI builds, Apple's internal factory firmware, run on a real nano. watchOS 2.2, 2.2.1 and 2.2.2 run in the [NanoEmu](https://github.com/tenspav/NanoEmu) emulator.

This project is an independent derivative of [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano).

## What the nano lacks, and what fills the gap

The nano was never meant to run watchOS. It has no Digital Crown, no pressure-sensing screen, no GPU that can run shaders and no paired iPhone. For each gap, this project first looks for a path that watchOS already has, and adds its own code only when there is none. That keeps faces, menus and settings behaving as they do on an Apple Watch.

| The nano lacks | What fills the gap |
| --- | --- |
| A Digital Crown | Volume Up and Volume Down send watchOS's own crown scroll events. Holding Volume Up zooms from the App Grid into the watch face, as a long turn of the crown does. |
| Force Touch | The nano reports that its screen has no Force Touch. watchOS then takes its own long-press path for such screens and opens the face switcher. |
| A GPU that runs shaders | The OpenGL ES 2.0 that watch faces use runs on the CPU. Shaders can be compiled on the Mac ahead of time. |
| Enough memory | The kernel compresses memory with LZ4, and each image runs only the daemons the nano can use. |
| A paired iPhone | Songs sync from a Mac. The system is set up as a standalone watch, and the Music app reads the local library. |
| An Apple Watch screen shape | Faces and the App Grid are laid out again for the whole 240×432 screen, on watchOS 2.2.2 for now. |

## What it does

- Runs the watchOS Carousel: watch faces, the App Grid, switching between apps, and Apple's own apps. Which app opens on which build is shown by the screenshots and Not done yet below: for example, Alarm was captured only on 2.1 and 2.2.1, and Music on 2.2.2 reaches only its main menu.
- Uses the nano's five buttons as the watch's controls. Home presses the crown, Volume Up and Volume Down turn it, Play/Pause goes back, and Power sleeps and wakes.
- On watchOS 2.2.2, tested in NanoEmu so far, a long press changes the watch face. There are 14 faces, including Hermès. A tap wakes the screen, and it stays on for 70 seconds after the last touch.
- Plays sound through the 3.5 mm headphone jack, measured in the emulator with the system audio player.
- Puts songs and playlists from a Mac straight into the disk image, with no iPhone. The Music app opens its main menu; picking and playing a song from the library does not work yet. A tool that lets Finder sync the nano like an iPod is experimental and not tested.

## Screenshots

Every screenshot below was taken from a running NanoEmu at the nano's native 240×432, with no editing.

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

### watchOS 2.2.2: every watch face

All 14 faces in the face library come from one start of watchOS 2.2.2 (13V604). Where a face was not captured full screen, the table says so instead of borrowing a screenshot from another version.

| Face | Screenshot | Status |
| --- | --- | --- |
| Utility | <img src="watchos/screenshots/watchos222/face-01-utility.png" width="120" alt="Utility"> | Full screen |
| Modular | <img src="watchos/screenshots/watchos222/face-02-modular.png" width="120" alt="Modular"> | Full screen |
| Simple | <img src="watchos/screenshots/watchos222/face-03-simple.png" width="120" alt="Simple"> | Full screen |
| Motion | <img src="watchos/screenshots/watchos222/face-04-motion.png" width="120" alt="Motion"> | Video plays full screen through the H.264 decoder (test release, NanoEmu); the screenshot predates it |
| Time-Lapse | <img src="watchos/screenshots/watchos222/face-05-timelapse-switcher.png" width="120" alt="Time-Lapse"> | Video plays full screen through the H.264 decoder (test release, NanoEmu); the screenshot is the face switcher |
| Astronomy | <img src="watchos/screenshots/watchos222/face-06-astronomy.png" width="120" alt="Astronomy"> | Full screen |
| Color | <img src="watchos/screenshots/watchos222/face-07-color.png" width="120" alt="Color"> | Full screen |
| Photo Album and Photos | <img src="watchos/screenshots/watchos222/face-08-09-photos-empty.png" width="120" alt="Photo Album and Photos"> | Empty state: no photos can be added without an iPhone yet |
| Solar | <img src="watchos/screenshots/watchos222/face-10-solar.png" width="120" alt="Solar"> | Full screen |
| Chronograph | <img src="watchos/screenshots/watchos222/face-11-chronograph.png" width="120" alt="Chronograph"> | Full screen |
| Mickey Mouse | <img src="watchos/screenshots/watchos222/face-12-mickey-switcher.png" width="120" alt="Mickey Mouse"> | Face switcher only; the full-screen face was not captured in this run |
| X-Large | <img src="watchos/screenshots/watchos222/face-13-xlarge.png" width="120" alt="X-Large"> | Full screen |
| Hermès | <img src="watchos/screenshots/watchos222/face-14-hermes.png" width="120" alt="Hermès"> | Full screen |

### watchOS 2.2.2 apps

<p>
  <img src="watchos/screenshots/watchos222/app-appgrid.png" width="120" alt="App Grid">
  <img src="watchos/screenshots/watchos222/app-settings.png" width="120" alt="Settings">
  <img src="watchos/screenshots/watchos222/app-settings-general.png" width="120" alt="Settings › General">
  <img src="watchos/screenshots/watchos222/app-settings-reduce-motion.png" width="120" alt="Settings › Reduce Motion">
  <img src="watchos/screenshots/watchos222/app-settings-nightstand.png" width="120" alt="Settings › Nightstand Mode">
  <img src="watchos/screenshots/watchos222/app-music.png" width="120" alt="Music">
  <img src="watchos/screenshots/watchos222/app-worldclock.png" width="120" alt="World Clock">
  <img src="watchos/screenshots/watchos222/app-calendar.png" width="120" alt="Calendar">
  <img src="watchos/screenshots/watchos222/app-photos.png" width="120" alt="Photos">
</p>

App Grid, Settings, General, Reduce Motion, Nightstand Mode, Music, World Clock, Calendar and Photos, from several starts of the same build. Music opens its main menu with no iPhone; picking a song from the library does not work yet. World Clock, Calendar and Photos open on their own empty screens, because nothing has been synced to them yet. Timer, Alarm, Activity, and Music on its first open, did not reach their first screen in the emulator; see Not done yet. The 2.2.1 Stopwatch and Alarm below show what two of them look like.

Sound cannot be screenshotted, so it was measured. On watchOS 2.2.2 in NanoEmu, the system audio player played a 440 Hz WAV and a 660 Hz AAC file to the headphone route. The emulator's audio output recorded tones measured at about 440 Hz and 665 Hz, at the levels in the files.

### watchOS 2.2, 2.2.1 and 2.2.2

<p>
  <img src="watchos/screenshots/watchos22-appgrid.png" width="160" alt="watchOS 2.2 App Grid">
  <img src="watchos/screenshots/watchos221-settings.png" width="160" alt="watchOS 2.2.1 Settings">
  <img src="watchos/screenshots/watchos221-stopwatch.png" width="160" alt="watchOS 2.2.1 Stopwatch">
  <img src="watchos/screenshots/watchos221-alarm.png" width="160" alt="watchOS 2.2.1 Alarm">
  <img src="watchos/screenshots/watchos222-settings-general.png" width="160" alt="watchOS 2.2.2 Settings, General">
</p>

The 2.2 App Grid, 2.2.1 Settings, Stopwatch and Alarm, and 2.2.2 Settings, General. Apps that need an iPhone, such as Messages, Mail, Maps and Weather, are left out of these images to save memory.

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
| watchOS 2.2.2 (13V604) | Not tested | Works, including watch faces. Starts on the watch face |

## Installing watchOS on your iPod nano

This project does not ship any Apple software. You make the watchOS 2.1 system image on your own Mac from Apple's restore file, and the release gives you the parts that are ours.

You need:

- An iPod nano 7th generation with [NanoApps](https://github.com/nfzerox/NanoApps#download-and-install-nanoapps) installed.
- A Mac with Python 3, about 6 GB of free space, and a Lightning cable.
- [ipsw](https://github.com/blacktop/ipsw): `brew install blacktop/tap/ipsw`

Then:

1. From the [latest release](../../releases/latest), download `xnu_watchos.bin`, `libn31ui.dylib` and the source code.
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

watchOS 2.2.2 has its own [test release](../../releases/tag/watchos-2.2.2), with every watch face and the H.264 video faces. It has been tested only in NanoEmu so far. Its release page has the steps, and it can run in NanoEmu on a Mac without a nano.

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

With a long press, the way Haptic Touch replaced 3D Touch on the iPhone. For now only watchOS 2.2.2 changes faces this way; watchOS 2.1 stays on the X-Large face.

## Not done yet

Each item below is a place to help. You do not need an iPod: NanoEmu runs every build on a Mac.

- Long press opens the face switcher. Force Touch menus inside apps, such as Add Alarm, are not checked yet.
- The first time the Music app opens, it can take longer than watchOS allows, and then it closes. Playing a song from the Music app is not checked yet.
- The Photos and Photo Album faces stay on their empty state. Without an iPhone, there is no way yet to add photos.
- The Motion and Time-Lapse faces play their H.264 video in NanoEmu. On a real nano the H.264 path is not tested yet.
- The dark screen at startup lasts minutes, and frame rate and touch response are not measured yet.
- Timer, Activity and Music do not reach their first screen on 2.2.2 in the emulator: watchOS stops waiting after 60 seconds and restarts the watch face. Alarm opens.
- Apps that need an iPhone, such as Messages, Mail and Maps, do not work.
- watchOS 3.0 and 4.3.2 do not reach their interface.
- Lightning headphones are not supported; use the 3.5 mm jack. Supporting them needs USB Audio Class.

The order of the work and the progress level of each build are in [ROADMAP.md](ROADMAP.md). The scripts, shims and deployment details are described in [watchos/README.md](watchos/README.md).

## Technical overview

watchOS on iPod nano uses the [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) kernel, an ARM XNU adapted to the nano's S5L8740 chip, and stretches it to run watchOS. watchOS 2 and later are built for the armv7k ABI. Behind the `n31_armv7k=1` boot argument, the kernel converts the system calls whose layout differs on armv7k. Memory compression is in [n31_zpager.c](xnu/osfmk/vm/n31_zpager.c).

The CPU draws the screen. The kernel loads a small library, [caprobe.c](watchos/shims/caprobe.c), into every app. It draws Carousel and the app in front into one shared surface, which the [display driver](xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7LeoDisplay.cpp) shows. The button mapping, the Force Touch report and local playback in the Music app are in the same library.

The OpenGL ES 2.0 that watch faces need is [ngl.c](watchos/nanogles/sw/ngl.c), which takes the place of Apple's inside Carousel. Its own [GLSL compiler](watchos/nanogles/sw/ngsl.c) handles shaders, and [ngsl_aotgen.c](watchos/nanogles/tools/ngsl_aotgen.c) can turn them into C code on the Mac ahead of time. Depth and stencil buffers get memory only when a draw uses them, which is how it fits in the nano's memory.

Music sync has two parts. On the Mac, [sync_music.py](watchos/tools/sync_music.py) writes songs and playlists into the disk image, and [usbmux_sync.py](watchos/tools/usbmux_sync.py) copies them over USB. For Finder sync, [n31_sync_shim.c](watchos/shims/n31_sync_shim.c) makes the nano answer as an iPod, and [finder_bridge.py](watchos/tools/finder_bridge.py) translates the sync protocol on the Mac.

Both watchOS 1.0 builds are NonUI builds: the factory firmware Apple uses for engineering and production tests. Instead of the watch interface, they open a launcher for test apps. `12S12130e` opens SwitchBoard, the launcher of Apple's NonUI builds. It is built for armv7, not armv7k, which is why it was the first watch system to start on the nano. `12S34501f` opens Sightglass, Apple's diagnostics launcher, whose interface suits a watch screen better than SwitchBoard's. Sightglass lists test apps and scripts, and can restart the device or keep the display on. `12S12130e` does not contain Sightglass; `12S34501f` has both launchers. On the nano, Sightglass runs with [a small stand-in](watchos/shims/sg_avstub.c) for an audio service the nano does not have. [BetaWiki](https://betawiki.net/wiki/WatchOS_1) lists `12S12130e` as the earliest known watchOS build, seen on a December 2013 Apple Watch prototype, and its photos of `12S34500n` show Sightglass as well.

Three side projects live in their own folders:

- [watchos/nanovm/](watchos/nanovm/) measures where the nano 7's memory goes and tries changes to the compressed-memory pager. None of its patches is in the default kernel yet.
- [watchos/nanobridge/](watchos/nanobridge/) holds precompiled shaders, repeatable baseline runs, and the first kernel work for watchOS 4.3.2. Its page-table patch is now in the default 2.2.2 kernel.
- [watchos/nanotranslate/](watchos/nanotranslate/) translates watchOS code ahead of time for the older iPod nano 6, whose CPU cannot run it directly. It is experimental, paused, and has never run on a real iPod.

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

Build NanoEmu first with `third_party/NanoEmu/emulator/build.sh`. Keep the source folder in a path with no spaces or colons: QEMU's build cannot handle either, and the script stops if it finds one.

```sh
watchos/run/run-emu-ctl.sh demo \
  w2/xnu_ios_wos2_n31audio.bin \
  w2/wos2.1-music.hfs \
  '85:shot,200:quit'
```

Set `NANO7_AUDIO_OUT=output.wav` to also save the sound as raw 44.1 kHz 16-bit stereo PCM.

### Lightning EarPods in NanoEmu (off by default)

NanoEmu can plug in a pair of virtual Lightning EarPods. When they are plugged in, watchOS sends its sound to them, and their volume buttons turn the EarPods' own output level up or down. watchOS 2.2.2 ignores volume keys, so this level is separate from the watch's volume and its volume display does not move. Unplugging them pauses playback. Choose Lightning EarPods in NanoEmu's menu to plug or unplug them, or start NanoEmu with `NANO7_LIGHTNING=earpods` to begin with them plugged in.

This needs a kernel built with patches 0038, 0050 and 0051 in that order, booted with `n31_adsp=1 n31_lightning=1`:

```sh
P=$PWD/watchos/patches
N31_EXTRA_PATCHES="$P/0038-n31-avc-engine.patch:$P/0050-n31-adsp-driver.patch:$P/0051-n31-lightning-earpods.patch:$P/0052-n31-mikey-volume-bypass-crown.patch" \
N31_BOOTARGS_EXTRA="n31_adsp=1 n31_lightning=1" N31_KOUT=$PWD/xnu_earpods.bin \
  bash watchos/rebuild/21-build-kernel-all.sh
```

The release kernel does not include it. Only mono sound has been checked so far; stereo is not verified.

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
