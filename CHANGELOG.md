# Changelog

All notable changes to AndroidOnVita are documented here.
This project follows [Keep a Changelog](https://keepachangelog.com/en/1.0.0/) conventions.

## [Unreleased]

## [0.1.0] - 2026-12-19

### What's New
- Added Android 8.1 Oreo Go Edition boot support for PlayStation Vita with hardware-accelerated 2D and 3D graphics, touchscreen, and physical button navigation.
- Added Wi-Fi networking, battery level and charging status reporting, speaker and headphone audio output, display sleep and wake, PS button LED notifications, and dynamic screen brightness on PlayStation Vita 2000 models.
- Added zero-copy GPU graphics memory sharing for faster launcher and interface rendering.
- Pre-installed F-Droid as the default app store alongside an optional microG add-on package for users who want Google Play Services compatibility.
- Added the AndroidOnVita VitaOS launcher with storage selection, pre-flight checks, and an on-device OS image downloader with resume support.

### What's Changed
- Switched the Android userland target from Android 10 Go to Android 8.1 Oreo Go after physical hardware benchmarks showed smoother UI performance on the 444 MHz processor.
- Configured the physical volume buttons to adjust media volume by default and enabled third-party app installation out of the box.
- Increased default user storage creation size and relaxed storage write syncing to reduce app installation and database stalls.
