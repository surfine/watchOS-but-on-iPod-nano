# Roadmap

English | [正體中文](ROADMAP.zh-TW.md)

**The priority is watchOS 2.2.2 on a real seventh-generation iPod nano.** Version 2.1 has run on hardware. 2.2.2 boots on hardware too, but slowly; the prebuilt image is not published yet. In NanoEmu, 2.2.2 adds face switching, video backgrounds and a layout for the tall display. Both qualify for L5 because the scale measures what you can do with apps.

[See the captures](README.md#222-in-nanoemu) · [Try it on a Mac](README.md#try-222-on-a-mac) · [Public test release](../../releases/tag/watchos-2.2.2)

## Status by build

| watchOS | NanoEmu | Real nano 7 |
|---|---|---|
| **2.2.2 · 13V604** | **L5**, see tests below | Boots, slow (no prebuilt yet) |
| 2.2.1 · 13V420 | L5 | Untested |
| 2.2 · 13V144 | L5 | Untested |
| 2.1 · 13S661 | L5 | [L5, hardware video](watchos/screenshots/watchos21-real-device.mp4) |
| 1.0 · 12S12130e / 12S34501f | SwitchBoard / Sightglass | Factory diagnostics |
| Internal 3.0 and 4.3.2 | Some services start, short of L3 | Untested |
| 5 through 8.8.2 | Research has yet to start | Untested |

## 2.2.2 tests · December 14, 2026

All observations below come from NanoEmu. Candidate and experimental builds cover different features. No single public image has passed all these tests.

| Task | Observed | Next test |
|---|---|---|
| Check the time | The picker lists 14 choices. Video plays. A long press sometimes takes two tries. | Switch faces and repeat sleep and wake on hardware. Measure touch latency and battery use. |
| Set a reminder | The candidate opened [Timer](watchos/screenshots/watchos222/timer.png) and [Alarm](watchos/screenshots/watchos222/alarm.png). Stopwatch showed its style picker and its [Analog face](watchos/screenshots/watchos222/stopwatch.png). Start, Stop and Start again were verified in NanoEmu (00:02.89 running, 00:07.29 frozen, 00:11.41 resumed). | Set an alarm and a countdown. Check both alerts during sleep. |
| Check another time zone | A tap on the city list opened [Tokyo](watchos/screenshots/watchos222/tokyo.png). | Add cities offline and check that they survive a restart. |
| Play local music | The release recipe now runs the first-boot data migration; after it, watchos/park-after-migration.sh parks the migration daemons. On such an image Music opens its root menu (Now Playing, My Music, Playlists) within the Carousel watchdog: tap to menu 9.6 s, 27.7 s and 12.0 s in three boots (NanoEmu). Without the migration (old image) medialibraryd stalls and the launch still times out. Cold starts reach the [menu](watchos/screenshots/music-cold-start.png) in about two minutes. | Play a track into wired headphones. Sync a playlist from a Mac and check track order and album art. |
| Connect headphones | The 3.5 mm path delivered test tones. A custom kernel decoded MP3 and handled volume on virtual EarPods. | Check stereo channels, volume, pause on unplug and continuous playback on hardware. |
| Connect over Bluetooth | Settings found a virtual NanoPad. Reconnection still failed. | Verify that pairing persists, then test reconnection and audio transport. |
| Photos, Calendar and Activity | Photos and Calendar showed empty states. Activity stalled while loading. | Import photos and events locally. Test step counting separately. |

## Near-term order

1. Confirm the clock, Music, Timer, Alarm and Settings in one image.
2. Music: pick a track and let it play into wired headphones (the timeout is gone on a migrated image with the migration daemons parked).
3. Move a playlist from a Mac into the image and check track order and album art.
4. Bluetooth: keep a pairing across a restart, then try audio.
5. Photos, Calendar and step counting with local data.
6. Repeat the whole list on a real nano.

## What daily use requires

**L6 means completing a task from start to finish.** Copy an album from a Mac and disconnect the cable. Pick a track in Music and plug in wired headphones. Put the display to sleep and check that playback continues. Wake the nano, skip a track and check the time. Confirm that the alarm sounds on schedule.

**L7 means repeating that on the same physical nano.** Record boot and wake times, playback duration and battery drain. Switch apps while listening and watch for interruptions or restarts under memory pressure. Reboot and check the library and settings. Report the build, kernel, conditions and failures alongside the results.

## Later work

Local features come first. Bluetooth tethering and podcasts come later. Apple Music, Spotify and the App Store have separate account and protocol requirements. None works here today. GPS, heart rate, cellular and Apple Pay require hardware the nano lacks and are outside the plan.

The next targets are 3.0 and 4.3.2. Check newer kernels on this 32-bit processor before assessing 5 through 8.8.2. The sixth-generation nano reached L0 in emulation. Its ARMv6 translation experiment is paused and remains untested on hardware.

## Progress levels

| Level | Meaning |
|---|---|
| L0 | The kernel starts. |
| L1 | A small program runs. |
| L2 | launchd and basic system messaging work. |
| L3 | The core background services run. |
| L4 | The watch face or App Grid appears. |
| L5 | You can open, use and close some Apple apps. |
| L6 | Music, clock and other core features work. |
| L7 | It survives sleep and wake, long playback and memory pressure. You can use it every day. |

Tests use Apple’s system software. We identify emulated hardware, retain memory limits and report failures separately for NanoEmu and hardware. We do not distribute Apple firmware.
