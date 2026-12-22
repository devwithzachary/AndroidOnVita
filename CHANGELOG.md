# Changelog

All notable changes to AndroidOnVita are documented here.
This project follows [Keep a Changelog](https://keepachangelog.com/en/1.0.0/) conventions.

## [Unreleased]

## [0.2.0] - 2026-12-22

### What's New
- Pre-installed Aurora Store alongside F-Droid so you can browse and install compatible Android apps without Google Play Services.
- Added a data storage size picker in the AndroidOnVita launcher supporting 2 GB, 3 GB, 4 GB, 6 GB, and 8 GB options with automatic FAT32 size protection.
- Added automatic checksum verification for OS image downloads in the AndroidOnVita launcher to catch corrupted transfers before installing.
- Added live percentage progress on the boot splash screen while first-boot data storage is created.
- Added support for an opt-in 500 MHz CPU boost alongside the 222 MHz system bus upgrade from LinuxOnVita 2.1.0.

### What's Changed
- Updated the underlying Linux 6.12 kernel to the LinuxOnVita 2.1.0 low-latency performance baseline, cutting launcher and status bar frame times roughly in half.
- Increased the default first-boot user data size from 2 GB to 3 GB and improved memory management to reduce app reloads and install stalls.
- Updated trusted root certificates so modern HTTPS connections work reliably in app stores and web views.
- Hardened installation checks to require SD2Vita storage with enough free space and block official Sony memory cards and internal flash until native drivers are ready.
- Routed the setup wizard directly to the OS downloader when Android system images have not been downloaded yet.

### What's Fixed
- Fixed crashes and black screens in games and apps that use both hardware-accelerated UI and OpenGL ES rendering at the same time.
- Fixed missing software audio decoders that prevented game music, sound effects, and system sounds from playing.
- Fixed horizontal striping on 16-bit image thumbnails and eliminated screenshot synchronization warnings.
- Fixed a startup timeout affecting Moonlight game streaming.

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
