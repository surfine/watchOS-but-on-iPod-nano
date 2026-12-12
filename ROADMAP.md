# Roadmap

English | [正體中文](ROADMAP.zh-TW.md)

The goal is a standalone music player and everyday tool on the iPod nano 7. It runs Apple's own watchOS, with no iPhone.

## Goals, in order

1. **watchOS 2.2.2 for daily use on a real nano 7.** This is the first goal.
2. **watchOS 3.0 and watchOS 4.3.2 on the nano 7.** 4.3.2 is the last release for the original Apple Watch.
3. **Research on later releases.** This covers watchOS 5 to 7 and watchOS 8.8.2, the last release for Apple Watch Series 3. We do not yet know if these releases can run on the nano 7.
4. **Research on the iPod nano 6.** The nano 6 has an older CPU (ARMv6). The plan is to translate watchOS 2 for that CPU on a Mac before it is copied to the device.

## What comes first

| Priority | Features |
|---|---|
| First | Local music, playlists, album art, the 3.5 mm headphone jack, sync from a Mac. Watch faces, alarms, timer, stopwatch, world clock. The settings you need. |
| Next | Photos, step counting, local calendar. |
| Later | Internet through Bluetooth tethering, podcasts, other features that need a network. |

Features that need hardware the nano does not have, such as GPS, heart rate, cellular or Apple Pay, are not planned. Streaming services and the App Store need their own accounts and protocols, so a working system does not make them work.

## Progress levels

| Level | Meaning |
|---|---|
| L0 | The kernel starts. |
| L1 | A small program runs. |
| L2 | launchd and basic system messaging work. |
| L3 | The core background services run. |
| L4 | The watch face or App Grid appears. |
| L5 | You can open, use and close Apple's apps. |
| L6 | Music, clock and other core features work. |
| L7 | It survives sleep and wake, long playback and memory pressure. You can use it every day. |

## Status

| watchOS | Emulator | Real nano |
|---|---|---|
| 1.0 (internal factory build) | — | Shows its own screen |
| 2.1 | L5 | L5 |
| 2.2 | L5 | Not yet tested |
| 2.2.1 | L5 | Not yet tested |
| 2.2.2 | L5 (Timer, Alarm and Music do not open yet) | Not yet tested |
| 3.0 (internal build) | L3, partly | Not yet tested |
| 4.3.2 | L3, partly | Not yet tested |
| 5 to 8.8.2 | Not yet studied | Not yet tested |
| nano 6 (any release) | L0 | Not yet tested |

## Work in progress

- **Graphics and hardware for 2.2.2.** We are adding the nano's GPU and DMA engine to the graphics path, then the audio hardware and the system services that Timer, Alarm and Music need.
- **A newer kernel.** We are checking if a newer Apple open-source kernel can still be built for this 32-bit CPU. The answer decides how we reach watchOS 4 and later.

## Rules we keep

- We run Apple's real system software. We do not imitate its interface.
- We do not fake success. We do not hide errors, invent hardware, or turn off memory limits to make a boot look better.
- Emulator results and results on a real nano are always reported apart.
- We do not distribute Apple firmware.
