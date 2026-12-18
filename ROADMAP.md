# AndroidOnVita Roadmap

This roadmap outlines the phased bring-up plan for running **Android 8.1 Oreo (API 27) Go Edition (LineageOS 15.1)** on the PlayStation Vita 1000 (OLED), PlayStation Vita 2000 (Slim LCD), and PlayStation TV (VTE-1000 HDMI) using the Linux 6.12 kernel and clean-room hardware drivers from **[LinuxOnVita](https://github.com/devwithzachary/LinuxOnVita)**.

> [!IMPORTANT]
> **Current Status:** Linux 6.12 kernel, `hwcomposer.vita` HWC2, SGX543 `libEGL_vita.so`, Marvell SD8787 Wi-Fi, and Wi-Fi ADB were verified on physical PS Vita 1000 hardware during our initial Android 10 Go bring-up (archived in `archive/android-10-go/`). Based on hardware CPU/GPU profiling (`200-823 ms` Java UI layout and `SkiaGL` shader complexity on the 444 MHz Cortex-A9), we are now transitioning the Android userland to **Android 8.1 Go (LineageOS 15.1)**.

---

## Bring-Up Pipeline

```mermaid
flowchart LR
    P0["Phase 0 (Current Gate)\nLinuxOnVita v2.0.0\nAudio + Battery + Sleep"] --> P1["Phase 1\nAndroid Kernel Fragment\n& Headless Init Boot"]
    P1 --> P2["Phase 2\nvita-drm HWC2 + Gralloc\n& SGX543 GLES 2.0 UI"]
    P2 --> P3["Phase 3\nWi-Fi, BT, Audio, Battery\n& Gamepad HALs"]
    P3 --> P4["Phase 4\nAndroid 8.1 Go Tuning\nzRAM, LMKD & App Store"]
    P4 --> P5["Phase 5\nAndroidOnVita.vpk\n& PSTV Support"]
```

---

## Release Milestones Overview

| Phase | Status | Milestone Theme | Primary Deliverables |
| :--- | :--- | :--- | :--- |
| **Phase 0** | **Ready (2.0.0 Branch)** | **`LinuxOnVita v2.0.0` Hardware Completion** | Native `WM1803E` + HDMI audio (`snd-soc-vita`), Syscon battery fuel gauge (`power_supply`), `PM_SUSPEND_MEM` deep sleep, and remaining SGX543 3D GPU polish in `../vita-linux`. |
| **Phase 1** | **In Progress** | **Android Kernel Fragment & Headless Init Boot** | Enable `binderfs`, `sync_file`, `CONFIG_BPF_SYSCALL`, and cgroup tuning on the Linux 6.12 kernel; boot minimal Android 10 `init`, `adbd` over Wi-Fi, and `logcat` on physical Vita hardware. |
| **Phase 2** | **Transitioning to 8.1 Go** | **Display, Touch & SGX543 Graphics Stack** | `hwcomposer.vita` (HWC2) and `libEGL_vita` (SGX543 GLES 2.0) proven on hardware; adapting to Android 8.1 Go legacy `HWUI` (`OpenGLRenderer`) for responsive 2D UI. |
| **Phase 3** | Planned | **Core Hardware HALs & Controls** | Wire up Marvell SD8787 Wi-Fi/Bluetooth HALs, TinyALSA audio HAL (`WM1803E` + 3.5mm jack sense + HDMI), Health/Battery HAL, Vita gamepad/touch `.kl`/`.idc` mapping, Slim LCD PWM backlight, and Power/Suspend HAL. |
| **Phase 4** | Planned | **Android 8.1 Go Performance & De-Googled App Stack** | Tune `ro.config.low_ram=true`, LZ4 zRAM, `lmkd` thresholds, and CDRAM memory budgets; integrate **F-Droid** and **optional microG** (no GMS bloat); validate real-world app performance on physical hardware. |
| **Phase 5** | Planned | **`AndroidOnVita.vpk` Installer & PSTV Polish** | Build the lightweight `AndroidOnVita.vpk` launcher/installer, on-device GitHub Releases downloader (`curl` resume + SHA-256) for SquashFS/EROFS `system.img`/`vendor.img` + optional microG, local `userdata.img`/`cache.img` creation, offline PC-transfer zip auto-detection, non-destructive OS upgrades, and PlayStation TV HDMI + controller-only UX. |

---

## Community & Feedback

* **Discord Community:** Join discussions and follow progress on [Discord](https://discord.gg/QdT9yCrKmV).
* **Issue Tracker:** Report issues or share ideas on the [GitHub Issue Tracker](https://github.com/devwithzachary/AndroidOnVita/issues).
* **Target Version Research:** Read the full technical rationale in [Android Target Version Research](docs/ANDROID_TARGET_RESEARCH.md).
