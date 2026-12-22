# AndroidOnVita - Android for PlayStation Vita

[![PS Vita](https://img.shields.io/badge/Platform-PlayStation%20Vita-blue.svg)](https://en.wikipedia.org/wiki/PlayStation_Vita)
[![Target](https://img.shields.io/badge/Android-8.1%20(Go%20Edition)-3DDC84.svg?logo=android&logoColor=white)](docs/ANDROID_TARGET_RESEARCH.md)
[![Kernel](https://img.shields.io/badge/Kernel-Linux%206.12-orange.svg)](https://github.com/devwithzachary/LinuxOnVita)
[![Architecture](https://img.shields.io/badge/Architecture-ARMv7--A%20(Cortex--A9)-green.svg)](https://developer.arm.com/Processors/Cortex-A9)
[![Status](https://img.shields.io/badge/Release-v0.2.0-3DDC84.svg)](ROADMAP.md)
[![Discord](https://img.shields.io/badge/Discord-Join%20Community-5865F2.svg?logo=discord&logoColor=white)](https://discord.gg/QdT9yCrKmV)
[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](LICENSE)

A dedicated port of **Android 8.1 Oreo (Go Edition)** for hacked PlayStation Vita consoles ([HENlo](https://vita.hacks.guide/using-henlo) / HENkaku / Enso 3.60 & 3.65) and PlayStation TV, powered by the **Linux 6.12 kernel and clean-room hardware drivers** developed in **[LinuxOnVita](https://github.com/devwithzachary/LinuxOnVita)**.

<p align="center">
  <img src="docs/images/vita_running_android.png" alt="PlayStation Vita 1000 running AndroidOnVita v0.2.0" width="760">
</p>

> [!IMPORTANT]
> **Project Status: `v0.2.0` Released (Android 8.1 Go / LineageOS 15.1)**
> `AndroidOnVita v0.2.0` boots **LineageOS 15.1 / Android 8.1 Oreo Go Edition (API 27)** on physical PS Vita 1000 hardware powered by **`LinuxOnVita v2.1.0`** (Linux 6.12 low-latency kernel overhaul, `222 MHz` System BUS, opt-in `500 MHz` CPU boost), `hwcomposer.vita` (HWC2), **zero-copy CDRAM `DRM_PRIME` graphics** with thread-local GLES/EGL (`20 ms` median Launcher, `23-27 ms` median SystemUI), Marvell SD8787 Wi-Fi, Wi-Fi ADB, native TinyALSA audio (`WM1803E` + HDMI) with `OMX` software audio codecs, Syscon battery reporting, OLED/LCD sleep and lights HALs, CPUFreq power HAL, pre-installed **F-Droid** and **Aurora Store**, `ISRG Root X1`/`X2` CAs, **optional microG**, and the `AndroidOnVita.vpk` installer with SHA-256 verification and configurable `2-8 GB` `userdata.img` sizing. Initial Android 10 Go bring-up is preserved in [archive/android-10-go/](archive/android-10-go/README.md).

---

## Quick Installation (`v0.2.0`)

> [!IMPORTANT]
> **Storage Requirements**
> - **SD2Vita required (`ux0:` or `uma0:`)** with at least **4.0 GB of free space** for the default `3 GB` `userdata.img` (`~530 MB` OS images + `3 GB` `userdata.img` + `64 MB` `cache.img` + headroom). The launcher also lets you pick `2 GB`, `3 GB`, `4 GB`, `6 GB`, or `8 GB` (FAT32 automatically clamps `4 GB+` to `3.75 GB`).
> - **Official Sony Memory Cards** (`xmc0:` or non-SD2Vita `ux0:`) and **internal storage** (`ur0:` / `imc0:`) are **not supported yet** because Linux 6.12 does not have an MSIF driver until `LinuxOnVita v2.3.0`.
> - **First-boot tip:** Creating `userdata.img` takes 1-2 minutes on first boot (live percentage shown on the boot splash). When the LineageOS Setup Wizard first appears, wait 1-2 minutes before tapping through so initial background setup finishes cleanly.

### Option A: Lightweight VPK + Wi-Fi Download (Recommended)
1. Download `AndroidOnVita.vpk` (~11 MB) from the [GitHub Releases](https://github.com/devwithzachary/AndroidOnVita/releases/tag/v0.2.0) page and install it via VitaShell.
2. Launch **AndroidOnVita** and follow the Setup Wizard to install the boot files into `ux0:android/` (pick your `userdata.img` size with `L`/`R` or touch).
3. Select **Download OS** to download and SHA-256 verify `system.img` and `vendor.img` over Wi-Fi (resumable if interrupted).
4. Select **Boot Android**. On first boot, `userdata.img` and `64 MB` `cache.img` are created automatically inside `ux0:android/`.

### Option B: Offline PC / SD Card Transfer
1. Download `AndroidOnVita-release-0.2.0.zip` from [GitHub Releases](https://github.com/devwithzachary/AndroidOnVita/releases/tag/v0.2.0) and extract it on your PC.
2. Transfer and install `AndroidOnVita.vpk` via VitaShell.
3. Copy the extracted `android/` folder to `ux0:android/` on your PS Vita.
4. *(Optional)* To install microG automatically on boot, copy `microg-addon.tar.gz` to `ux0:android/` before booting.
5. Launch **AndroidOnVita** and select **Boot Android**.

---

## Hardware Support Matrix (`v0.2.0`)

| Hardware Subsystem | Status (`v0.2.0`) | Target Milestone |
| :--- | :--- | :--- |
| **CPU & DVFS (`111-444 MHz`, opt-in `500 MHz`)** | Working (`vita-cpufreq` + `power.vita` + `222 MHz` BUS) | `v0.2.0` |
| **Display & 2D/3D GPU (SGX543MP4+)** | Working (zero-copy CDRAM `DRM_PRIME`, thread-local GLES 2.0, minor app shader glitches remain) | `v0.3.0` polish |
| **Front Touchscreen & Physical Controls** | Working (landscape, Volume +/- controls Media, PS Button, D-Pad/buttons) | `v0.1.0` |
| **Wi-Fi (Marvell SD8787)** | Working (`mwifiex_sdio` + Wi-Fi ADB on port `5555`) | `v0.1.0` |
| **Audio (`WM1803E` Speakers + 3.5mm Jack)** | Working (`audio.primary.vita` + `OMX` software audio codecs) | `v0.2.0` |
| **Battery & Charger Telemetry** | Working (Syscon fuel gauge `%`, voltage, temp, charging state) | `v0.1.0` |
| **Display Sleep & Lights** | Working on Vita 1000 OLED (sleep/wake + PS LED); Vita 2000 I2C1 `0x64` PWM implemented | `v0.9.0` Vita 2000 validation |
| **PlayStation TV (HDMI + USB + Ethernet)** | Kernel/DTB ready; Android validation & controller-only UX pending | `v0.9.0` |
| **Bluetooth Audio & Controllers** | Deferred (SD8787 `btmrvl_sdio` coexistence) | `v0.3.0` |
| **Wired USB ADB / MTP & 6-Axis IMU** | Planned (`LinuxOnVita v2.1.0` dependency) | `v0.4.0` |
| **Hardware H.264 Video Decode** | Planned (`LinuxOnVita v2.2.0` Venezia DSP dependency) | `v0.5.0` |
| **Official Sony Card (`MSIF`), Cameras & DMA** | Planned (`LinuxOnVita v2.3.0` dependency) | `v1.0.0` |

> [!NOTE]
> Dynamic LCD backlight brightness adjustment is hardware-specific to **PS Vita 2000 (Slim LCD)** models. **PS Vita 1000 (OLED)** uses fixed hardware gamma (display sleep/wake works, no PWM slider), and **PlayStation TV** outputs over HDMI (brightness is controlled by the connected display).

---

## Hardware & Platform Baseline

- **Target Android Version:** **LineageOS 15.1 / Android 8.1 Oreo (API 27) Go Edition** (`armeabi-v7a`, `ro.config.low_ram=true`, de-Googled with **F-Droid** and **optional microG**). Android 10 Go bring-up is preserved in [archive/android-10-go/](archive/android-10-go/README.md).
- **CPU:** Quad-core ARM Cortex-A9 SMP up to 444 MHz (`vita-cpufreq`).
- **Memory:** 512 MB LPDDR2 main RAM + 128 MB dedicated CDRAM (zero-copy `DRM_PRIME` window/GPU buffers kept out of main system RAM) + 384 MB LZ4 zRAM.
- **Graphics:** PowerVR SGX543MP4+ 2D/3D acceleration (`vita-drm` atomic KMS, `libEGL_vita.so`, `libGLESv2_vita.so` up to OpenGL ES 2.0, `hwcomposer.vita` HWC2).
- **Distribution Model:** Split-image layout in `ux0:android/` (`ANDONVITA` Title ID, isolated from `LinuxOnVita`'s `LNXONVITA` / `ux0:linux/`). `AndroidOnVita.vpk` (~11 MB) never bundles `system.img` or `vendor.img`.

---

## Building from Source

```bash
./build.sh image        # Build Docker build environments (kernel + Android)
./build.sh initramfs    # Build Stage-1 BusyBox loopback initramfs
./build.sh kernel       # Build Linux 6.12 Android kernel + DTBs
./build.sh loaders      # Build VitaSDK baremetal loaders and AndroidOnVita.vpk
./build.sh sync         # Sync LineageOS 15.1 source tree and apply patches
./build.sh android      # Build LineageOS 15.1 system.img and vendor.img
./build.sh microg       # Build optional microg-addon.tar.gz archive
./build.sh release 0.2.0 # Package VPK, OS images, checksums, and offline zip
```

---

## Documentation

- **[Project Roadmap](ROADMAP.md)** - Release milestones from `v0.1.0` through `v1.0.0` and `LinuxOnVita` roadmap dependencies.
- **[Architecture Plan](docs/ARCHITECTURE_PLAN.md)** - Design decisions (LineageOS 15.1, zero-copy CDRAM graphics, shared kernel, `ANDONVITA` / `ux0:android/` isolation, ergonomics).
- **[Android Target Version Research](docs/ANDROID_TARGET_RESEARCH.md)** - Hardware-measured evaluation of Android 7.1 through 13+ on PS Vita hardware and why we moved from Android 10 Go to Android 8.1 Go.
- **[Changelog](CHANGELOG.md)** - Release history and upcoming changes.
- **[AI Usage Policy](AI.md)** - Guidelines for AI-assisted contributions and human ownership.

---

## Repository Layout

```text
AndroidOnVita/
├── app/        # AndroidOnVita.vpk VitaOS bootstrapper and installer
├── archive/    # Preserved Android 10 Go (LineageOS 17.1) bring-up work
├── configs/    # Kernel config fragments and Android build configs
├── design/     # Material Design 3 color tokens shared by launcher tools
├── device/     # Android device tree (device/sony/vita/), HALs, and init scripts
├── docker/     # Automated Docker build environment and build scripts
├── docs/       # Architecture notes and target research
├── initramfs/  # Stage-1 BusyBox loopback mounter and diagnostics shell
├── manifests/  # LineageOS local_manifests XMLs
├── output/     # Compiled VPK, kernel, OS images, and release assets (gitignored)
├── patches/    # LineageOS and baremetal loader patches
├── scripts/    # Patch helper, optional microG builder, and release packager
├── sources/    # Cloned upstream source trees (gitignored)
└── tools/      # Stage-1 boot splash utility (vita-android-splash)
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
