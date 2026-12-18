# AndroidOnVita - Android for PlayStation Vita

[![PS Vita](https://img.shields.io/badge/Platform-PlayStation%20Vita-blue.svg)](https://en.wikipedia.org/wiki/PlayStation_Vita)
[![Target](https://img.shields.io/badge/Android-8.1%20(Go%20Edition)-3DDC84.svg?logo=android&logoColor=white)](docs/ANDROID_TARGET_RESEARCH.md)
[![Kernel](https://img.shields.io/badge/Kernel-Linux%206.12-orange.svg)](https://github.com/devwithzachary/LinuxOnVita)
[![Architecture](https://img.shields.io/badge/Architecture-ARMv7--A%20(Cortex--A9)-green.svg)](https://developer.arm.com/Processors/Cortex-A9)
[![Status](https://img.shields.io/badge/Status-Phase%201%20--%20Active%20Bring--Up-blue.svg)](ROADMAP.md)
[![Discord](https://img.shields.io/badge/Discord-Join%20Community-5865F2.svg?logo=discord&logoColor=white)](https://discord.gg/QdT9yCrKmV)
[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](LICENSE)

A dedicated port of **Android 8.1 Oreo (Go Edition)** for hacked PlayStation Vita consoles ([HENlo](https://vita.hacks.guide/using-henlo) / HENkaku / Ensō 3.60 & 3.65) and PlayStation TV, powered by the **Linux 6.12 kernel and clean-room hardware drivers** developed in **[LinuxOnVita](https://github.com/devwithzachary/LinuxOnVita)**.

> [!IMPORTANT]
> **Project Status: Phase 1-2 Kernel/Graphics Proven -> Pivoting Userland to Android 8.1 Go**
> `AndroidOnVita` proved Linux 6.12, `hwcomposer.vita` (HWC2), PowerVR SGX543MP4+ `libEGL_vita.so`, Marvell SD8787 Wi-Fi, and Wi-Fi ADB on physical PS Vita 1000 hardware during our Android 10 Go bring-up (archived in `archive/android-10-go/`). Hardware profiling showed Android 10's Java UI layout (`200-823 ms` per frame) and `SkiaGL` procedural shaders are too heavy for the 444 MHz Cortex-A9, so the userland is now moving to **LineageOS 15.1 / Android 8.1 Oreo Go Edition (API 27)** for faster performance and legacy `HWUI` `OpenGLRenderer` acceleration.

---

## Target Architecture & Hardware Baseline

`AndroidOnVita` builds directly on the `LinuxOnVita v2.0.0+` Linux 6.12 kernel, baremetal loaders, and clean-room Vita drivers:

- **Target Android Version:** **LineageOS 15.1 / Android 8.1 Oreo (API 27) Go Edition** (`armeabi-v7a`, `ro.config.low_ram=true`, de-Googled with **F-Droid** and **optional microG**). Android 10 Go bring-up is preserved in [archive/android-10-go/](archive/android-10-go/README.md). See **[Android Target Version Research](docs/ANDROID_TARGET_RESEARCH.md)** and **[Architecture Plan](docs/ARCHITECTURE_PLAN.md)** for the full hardware, kernel, and graphics plan.
- **CPU:** Quad-core ARM Cortex-A9 SMP up to 444 MHz (`vita-cpufreq`).
- **Memory:** 512 MB LPDDR2 main RAM + 128 MB dedicated CDRAM (keeping display scanout and GPU buffers out of main system RAM) + LZ4 zRAM.
- **Graphics:** PowerVR SGX543MP4+ 2D/3D acceleration (`vita-drm` atomic KMS, `libgbm`, `libEGL`, `libGLESv2` up to OpenGL ES 2.0).
- **Connectivity & Peripherals:** Marvell 88W8787 Wi-Fi and Bluetooth, front/rear touch, dual analog sticks + gamepad, `WM1803E` + HDMI audio, and Syscon battery fuel gauge (via `LinuxOnVita v2.0.0`).
- **Distribution Model:** Split-image layout in `ux0:android/` using a lightweight `AndroidOnVita.vpk` (~15-25 MB) that downloads compressed `system.img` + `vendor.img` (+ optional microG) from GitHub Releases (or auto-detects offline PC-transferred images from `AndroidOnVita-release-<version>.zip`) while generating `userdata.img` and `cache.img` locally on-device for non-destructive upgrades.

---

## Documentation

- **[Architecture Plan](docs/ARCHITECTURE_PLAN.md)** - Locked design decisions (LineageOS 15.1, two-stage graphics bring-up, shared kernel, `ANDONVITA` / `ux0:android/` isolation, Wi-Fi ADB, ergonomics).
- **[Android Target Version Research](docs/ANDROID_TARGET_RESEARCH.md)** - Hardware-measured evaluation of Android 7.1 through 13+ on PS Vita hardware and why we moved from Android 10 Go to Android 8.1 Go.
- **[Project Roadmap](ROADMAP.md)** - Phased bring-up milestones from `LinuxOnVita v2.0.0` completion through full Android 8.1 Go & PSTV support.
- **[Changelog](CHANGELOG.md)** - Release history and upcoming changes.
- **[AI Usage Policy](AI.md)** - Guidelines for AI-assisted contributions and human ownership.

---

## Planned Repository Layout

```text
AndroidOnVita/
├── app/        # AndroidOnVita.vpk VitaOS bootstrapper and installer
├── archive/    # Preserved Android 10 Go (LineageOS 17.1) bring-up work
├── configs/    # Kernel config fragments and Android build configs
├── device/     # Android device tree (device/sony/vita/), HALs, and init scripts
├── docker/     # Automated Docker build environment
├── docs/       # Architecture notes and target research
├── initramfs/  # System-as-Root loopback mounter and recovery/updater menu
├── manifests/  # LineageOS local_manifests XMLs
├── output/     # Compiled VPK, kernel, and Android system images (gitignored)
├── patches/    # AOSP/LineageOS and kernel patches
└── sources/    # Cloned upstream source trees (gitignored)
```

---

## Credits & Upstream Sources

`AndroidOnVita` stands on the shoulders of the PS Vita homebrew and Linux reverse-engineering community:

- **[LinuxOnVita](https://github.com/devwithzachary/LinuxOnVita)** - Linux 6.12 kernel, `vita-drm`, clean-room PowerVR SGX543MP4+ 2D/3D drivers, audio, battery, and baremetal boot stack.
- **[incognitojam](https://github.com/incognitojam)** - Modern Linux 6.12 port (`linux_vita`, `vita-linux-port`).
- **[xerpi (Sergi Granell)](https://github.com/xerpi)** - Original Linux on PS Vita pioneer (`linux_vita`, `vita-baremetal-loader`, `vita-libbaremetal`).
- **[DvaMishkiLapa](https://github.com/DvaMishkiLapa)** - `vita_plugin_linux_loader` bootstrapper foundation.
- **[Team Molecule & taiHEN](https://github.com/henkaku)** - HENkaku jailbreak and taiHEN kernel framework.
- **[VitaSDK](https://vitasdk.org/)** - Open-source PlayStation Vita software development kit.

---

## Community, Contributing & AI Policy

Have questions or want to follow progress? Join the **[Discord Community](https://discord.gg/QdT9yCrKmV)**.

Please review our **[AI Usage Policy](AI.md)** before contributing. All code submitted must be thoroughly reviewed and personally owned by the human author; automated bot PRs are not accepted.

---

## Support the Project

<div align="center">
  <a href="https://www.patreon.com/DevWithZachary"><img src="https://img.shields.io/badge/Patreon-Become%20a%20Patron-F96854.svg?logo=patreon&logoColor=white&style=for-the-badge" alt="Patreon" /></a>
  &nbsp;
  <a href="https://www.buymeacoffee.com/devwithzachary"><img src="https://img.shields.io/badge/Buy%20Me%20a%20Coffee-Tip%20the%20Dev-FFDD00.svg?logo=buymeacoffee&logoColor=black&style=for-the-badge" alt="Buy Me a Coffee" /></a>
</div>

---

## License

`AndroidOnVita` is licensed under the [GNU General Public License v3.0](LICENSE) (GPL-3.0).
Upstream source trees (AOSP, LineageOS, Linux kernel, VitaSDK) retain their respective licenses.
