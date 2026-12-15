# AndroidOnVita Roadmap

This roadmap outlines the phased bring-up plan for running **Android 10 (API 29) Go Edition** on the PlayStation Vita 1000 (OLED), PlayStation Vita 2000 (Slim LCD), and PlayStation TV (VTE-1000 HDMI) using the Linux 6.12 kernel and clean-room hardware drivers from **[LinuxOnVita](https://github.com/devwithzachary/LinuxOnVita)**.

> [!IMPORTANT]
> **Current Gate (Phase 0):** Active Android implementation is paused until `LinuxOnVita v2.0.0` finishes native on-board audio (`WM1803E` + HDMI), Syscon battery fuel gauge telemetry, and `PM_SUSPEND_MEM` deep sleep.

---

## Bring-Up Pipeline

```mermaid
flowchart LR
    P0["Phase 0 (Current Gate)\nLinuxOnVita v2.0.0\nAudio + Battery + Sleep"] --> P1["Phase 1\nAndroid Kernel Fragment\n& Headless Init Boot"]
    P1 --> P2["Phase 2\nvita-drm HWC2 + Gralloc\n& SGX543 GLES 2.0 UI"]
    P2 --> P3["Phase 3\nWi-Fi, BT, Audio, Battery\n& Gamepad HALs"]
    P3 --> P4["Phase 4\nAndroid 10 Go Tuning\nzRAM, LMKD & App Store"]
    P4 --> P5["Phase 5\nAndroidOnVita.vpk\n& PSTV Support"]
```

---

## Release Milestones Overview

| Phase | Status | Milestone Theme | Primary Deliverables |
| :--- | :--- | :--- | :--- |
| **Phase 0** | **In Progress (Upstream)** | **`LinuxOnVita v2.0.0` Hardware Completion** | Native `WM1803E` + HDMI audio (`snd-soc-vita`), Syscon battery fuel gauge (`power_supply`), `PM_SUSPEND_MEM` deep sleep, and remaining SGX543 3D GPU polish in `../vita-linux`. |
| **Phase 1** | Planned | **Android Kernel Fragment & Headless Init Boot** | Enable `binderfs`, `sync_file`, `CONFIG_BPF_SYSCALL`, and cgroup tuning on the Linux 6.12 kernel; boot minimal Android 10 `init`, `adbd` over Wi-Fi, and `logcat` on physical Vita hardware. |
| **Phase 2** | Planned | **Display, Touch & SGX543 Graphics Stack** | Implement `gralloc` + `drm_hwcomposer` (HWC2) on `vita-drm` CDRAM GEM buffers; integrate clean-room `libEGL` + `libGLESv2` (`EGLImage` DMA-BUF import) for `SurfaceFlinger` and `HWUI` (`SkiaGL`). |
| **Phase 3** | Planned | **Core Hardware HALs & Controls** | Wire up Marvell SD8787 Wi-Fi/Bluetooth HALs, TinyALSA audio HAL (`WM1803E` + 3.5mm jack sense + HDMI), Health/Battery HAL, Vita gamepad/touch `.kl`/`.idc` mapping, Slim LCD PWM backlight, and Power/Suspend HAL. |
| **Phase 4** | Planned | **Android 10 Go Performance & De-Googled App Stack** | Tune `ro.config.low_ram=true`, LZ4 zRAM, `lmkd` thresholds, and CDRAM memory budgets; integrate **F-Droid** and **optional microG** (no GMS bloat); validate real-world app performance on physical hardware. |
| **Phase 5** | Planned | **`AndroidOnVita.vpk` Installer & PSTV Polish** | Build the lightweight `AndroidOnVita.vpk` launcher/installer, on-device GitHub Releases downloader (`curl` resume + SHA-256) for SquashFS/EROFS `system.img`/`vendor.img` + optional microG, local `userdata.img`/`cache.img` creation, offline PC-transfer zip auto-detection, non-destructive OS upgrades, and PlayStation TV HDMI + controller-only UX. |

---

## Community & Feedback

* **Discord Community:** Join discussions and follow progress on [Discord](https://discord.gg/QdT9yCrKmV).
* **Issue Tracker:** Report issues or share ideas on the [GitHub Issue Tracker](https://github.com/devwithzachary/AndroidOnVita/issues).
* **Target Version Research:** Read the full technical rationale in [Android Target Version Research](docs/ANDROID_TARGET_RESEARCH.md).
