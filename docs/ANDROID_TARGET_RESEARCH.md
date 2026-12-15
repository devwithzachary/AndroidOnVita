# Android Target Version Research for PlayStation Vita

This document evaluates which Android version `AndroidOnVita` should target to balance **smooth performance on PS Vita hardware**, **compatibility with familiar modern apps**, and **clean integration with our Linux 6.12 kernel** from `LinuxOnVita v2.0.0`.

---

## 1. Target Hardware & Kernel Baseline (Post-LinuxOnVita v2.0.0)

`AndroidOnVita` will start after `LinuxOnVita v2.0.0` finishes, giving us a mature hardware foundation:

- **CPU & ABI**: Quad-core 32-bit ARMv7-A Cortex-A9 SMP at up to 444 MHz (`armeabi-v7a` only, NEON/VFPv3). No 64-bit `arm64-v8a` execution.
- **Memory**: 512 MB main LPDDR2 DRAM (~496 MB usable) plus **128 MB dedicated CDRAM**.
  - *Key Vita Advantage*: Unlike typical 512 MB Android devices that carve 64-128 MB out of main RAM for display scanout and GPU textures, the PS Vita keeps its `vita-drm` framebuffer and PowerVR SGX543MP4+ heaps in dedicated CDRAM. Paired with LZ4 zRAM and optional SD2Vita swap, main LPDDR2 behaves closer to a ~640 MB budget for Android apps and services.
- **GPU**: PowerVR SGX543MP4+ (4-core, up to 222 MHz) backed by clean-room `vita-drm`, `libgbm`, `libEGL`, `libGLESv2`, and `libGLESv1_CM` with `EGL_EXT_image_dma_buf_import` / `glEGLImageTargetTexture2DOES`.
  - *Strict Ceiling*: **OpenGL ES 2.0** (no OpenGL ES 3.0+, no Vulkan).
- **Display**: 960x544 OLED (Vita 1000), 960x544 LCD with I2C PWM backlight (Vita 2000), and 1280x720p60 HDMI via ADV7533 (PlayStation TV).
- **Kernel**: Mainline-derived **Linux 6.12** from `LinuxOnVita v2.0.0` (Wi-Fi/Bluetooth via Marvell SD8787, touchscreen, dual-stick gamepad, atomic DRM/KMS, SGX543 2D/3D, ALSA audio via `WM1803E` + HDMI, Syscon battery fuel gauge `power_supply`, and `PM_SUSPEND_MEM` deep sleep).
  - *Android Kernel Additions Required*: `CONFIG_ANDROID_BINDER_IPC`, `CONFIG_ANDROID_BINDERFS`, `CONFIG_SYNC_FILE`, `CONFIG_BPF_SYSCALL` / `CONFIG_BPF_JIT`, and cgroup compatibility flags.

---

## 2. Candidate Android Version Comparison

| Version (API) | Official 512 MB Go Support | 32-bit (`armeabi-v7a`) | GLES 2.0 SurfaceFlinger / HWUI | Linux 6.12 Kernel Friction | 2026 Familiar App Compatibility | Runtime Responsiveness (512 MB + CDRAM) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Android 7.1.2 (API 25)** | Pre-Go (`svelte` low-RAM) | Yes | Yes (legacy HWC/HWUI) | **High**: requires `/dev/ashmem` backport + strict cgroup v1 | **Poor**: dropped by Chrome, Firefox, Discord, YouTube, many apps | Very fast, minimal footprint |
| **Android 8.1 Oreo Go (API 27)** | Yes (512 MB) | Yes | Yes (GLES 2.0 baseline) | **High**: `ashmem` removed in Linux 5.18 (needs kernel backport or `libcutils` patch) + cgroup v1 | **Aging**: Chrome 139 (Aug 2025) dropped Android 8/9; frozen at Chrome 138 / older WebView | **Best** raw speed & lowest RAM (~300-350 MB baseline) |
| **Android 9 Pie Go (API 28)** | Yes (512 MB) | Yes | Yes (GLES 2.0 + SkiaGL) | **High**: still relies on `ashmem` + strict cgroup v1 | **Aging**: dropped by Chrome 139+ (frozen at Chrome 138); slightly newer SDKs than 8.1 | Moderate (~380-420 MB baseline), heavier than 8.1 |
| **Android 10 Go (API 29)** | **Yes (last 512 MB Go release)** | Yes | **Yes** (GLES 2.0 in CDD, SkiaGL) | **Low-Medium**: introduced `memfd` in `libcutils/ashmem-dev.cpp` + hybrid cgroup v2; `bpfloader` solvable via kernel config + sysctl | **Strong**: meets Chrome 139+ / WebView `minSdkVersion` (API 29), Firefox (API 26+), Spotify, Discord, NewPipe, Moonlight, RetroArch | **Manageable** with Go flags, CDRAM offload, LZ4 zRAM, and de-Googled stack |
| **Android 11 Go (API 30)** | **No** (raised to 1 GB min) | Yes | Yes (GLES 2.0 in CDD) | Low (`memfd`, `binderfs`, cgroup v2) | Very strong | **Poor**: baseline exceeds 512 MB, heavy zRAM thrashing & OOMs |
| **Android 12 / 13+ (API 31+)** | **No** (1 GB / 2 GB min) | Phasing out | Risky (heavy GLES 3.0+ / Skia expectations) | Low | Very strong | **Unusable** on 512 MB + 444 MHz Cortex-A9 |

### Key Ecosystem Cutoff: August 2025 Chrome 139 / WebView
In August 2025, Google Chrome 139 officially dropped Android 8.0, 8.1, and 9.0, raising `minSdkVersion` to **Android 10 (API 29)**. Because Android System WebView tracks the same Chromium baseline, targeting Android 10 ensures modern WebView rendering, TLS/certificate compatibility, and continued support from browsers and hybrid apps without being stuck on frozen legacy builds.

### 32-bit `armeabi-v7a` App Ecosystem Reality
Because the PS Vita is a 32-bit ARMv7-A SoC, it can only run `armeabi-v7a` (or architecture-independent DEX/Java/Kotlin) APKs:
- **Works Well on Android 10 Go (`armeabi-v7a`)**: F-Droid, Aurora Store, Firefox (`armeabi-v7a` builds), NewPipe, VLC, RetroArch, PPSSPP, ScummVM, Moonlight, Spotify, and lightweight messaging/utility apps.
- **Limitations**: Apps or game engines that ship `arm64-v8a`-only native `.so` libraries (such as heavy modern 3D mobile games) cannot run on ARMv7 hardware regardless of Android version.

---

## 3. Confirmed Decision & Fallback Strategy

### Confirmed Primary Target: Android 10 (API 29) Go Edition (De-Googled)
`AndroidOnVita` targets **Android 10 (API 29) Go Edition** (AOSP 10 / LineageOS 17.1 base, 32-bit `armeabi-v7a`, `ro.config.low_ram=true`), shipped **de-Googled** by default with **F-Droid** and **optional microG** (for users who want signature spoofing / Play Services compatibility without bundling full GMS).

Why Android 10 Go is the sweet spot:
1. **Last Official 512 MB Release**: Android 10 is the final version engineered and certified by Google for 512 MB RAM Go devices.
2. **Modern App & WebView Floor**: Clears the Android 10 (API 29) `minSdkVersion` floor used by Chrome 139+, modern Android System WebView, and current 2025-2026 apps.
3. **Cleanest Linux 6.12 Integration**: Linux 6.12 removed `/dev/ashmem` (dropped in Linux 5.18). Android 10's `libcutils/ashmem-dev.cpp` natively supports `memfd_create()`, avoiding invasive kernel backports, and works cleanly with `binderfs`, `sync_file`, and modern `drm_hwcomposer`.
4. **OpenGL ES 2.0 Compatible**: Android 10 CDD preserves full OpenGL ES 2.0 support across SurfaceFlinger (`RenderEngine`) and `HWUI` / SkiaGL, matching the PowerVR SGX543MP4+ ceiling.
5. **CDRAM Headroom**: Offloading display scanout and GPU allocations to the Vita's separate 128 MB CDRAM leaves significantly more of the 512 MB LPDDR2 free for Android's ART runtime and foreground apps than standard 512 MB phones had.

### Emergency Bring-Up Fallback: Android 8.1 Oreo (API 27) Go Edition
Keep **Android 8.1 Oreo (API 27) Go Edition** (AOSP 8.1 / LineageOS 15.1) documented only as an emergency fallback **if** Phase 1-2 hardware benchmarking on physical PS Vita shows that Android 10's ART/SystemUI footprint causes unacceptable UI stutter or OOM kills even with Go configuration, CDRAM offload, and LZ4 zRAM.

- **Fallback Tradeoffs**: Android 8.1 Go is noticeably lighter (~300-350 MB baseline) and avoids `bpfloader`, but freezes Chrome/WebView at v138 and requires restoring `ashmem` (kernel backport or `libcutils` emulation) plus legacy cgroup v1 configuration on Linux 6.12.

---

## 4. Key Architecture & Porting Risks to Validate at Bring-Up

1. **Graphics Stack Bridge (`vita-drm` + SGX543 GLES 2.0)**:
   - Implement `gralloc` and `drm_hwcomposer` (HWC2) on top of `vita-drm` CDRAM GEM buffers and `DRM_IOCTL_VITA_PTLA_*` / `EGLImage` DMA-BUF import.
   - Validate early boot with software/CPU composition if needed, then switch `SurfaceFlinger` and `HWUI` (`SkiaGL`) to hardware SGX543 GLES 2.0.
2. **Memory & Swap Tuning (512 MB LPDDR2)**:
   - Enable LZ4 zRAM (256-384 MB) and tune `lmkd` (Low Memory Killer Daemon) thresholds aggressively for 512 MB.
   - Avoid bundling full Google Mobile Services (GMS), which alone consumes 150-250 MB of background RAM.
   - Disable live wallpapers, heavy system animations, and unnecessary background services via `ro.config.low_ram=true`.
3. **Storage & VitaOS Safety**:
   - Store Android partitions (`system`, `vendor`, `userdata`, `cache`) as loopback images or dedicated partitions on SD2Vita (`ux0:`), keeping VitaOS partitions protected during early bring-up.
4. **Input & Hardware Controls Mapping**:
   - Map front touchscreen, rear touchpad, and physical Vita gamepad (`vita-buttons`) via Android `.kl` / `.kcm` / `.idc` files.
   - Map PS Button to `KEY_HOME` (or `Back`/overview chord), Volume buttons to Android `VOLUME_UP`/`VOLUME_DOWN`, and Power button to Android screen sleep / `PM_SUSPEND_MEM`.

---

## 5. Distribution & Storage Architecture

Unlike Alpine Linux (which can be bootstrapped from small packages on-device), Android requires a pre-compiled OS image built in Docker/CI. To keep installation fast and safe on PS Vita hardware, `AndroidOnVita` uses a **split-image** model stored in `ux0:android/`:

1. **Pre-Built Read-Only OS Images (Downloaded from GitHub Releases)**:
   - `system.img` + `vendor.img`: Formatted as compressed **SquashFS or EROFS (LZ4/ZSTD)** (~300-450 MB combined), staying well under GitHub Releases' 2 GB per-file limit with SHA-256 checksums. Compressed read-only images avoid double extraction space on SD cards and improve read throughput over the Vita's SDIO bus.
   - Optional `microg` addon (~15-25 MB): Downloaded only if the user opts into microG during first-launch setup.
2. **On-Device Generated Writable Images**:
   - `userdata.img`: Empty `ext4` or `f2fs` image created locally on the Vita during first-launch setup, sized by the user (e.g. 4 GB, 8 GB, or 16 GB; capped under 4 GB if FAT32 is detected).
   - `cache.img`: Small (~128-256 MB) `ext4` image created locally.
3. **Dual Distribution Paths**:
   - **Lightweight `AndroidOnVita.vpk` (~15-25 MB, Default)**: Bundles only the VitaOS launcher, baremetal loaders, `*.dtb`, and Linux 6.12 `zImage` with a graphical first-launch installer (never bundling `system.img`/`vendor.img` inside the `.vpk`, avoiding slow VitaShell unzipping and 2x space overhead). On first boot, the installer connects to Wi-Fi, downloads `system.img` + `vendor.img` (+ optional microG) with `curl` resume and SHA-256 verification, creates `userdata.img`/`cache.img`, and boots Android.
   - **Offline `AndroidOnVita-release-<version>.zip` (PC Transfer)**: Includes the VPK plus `system.img` and `vendor.img` for users transferring files via USB or SD card reader. When pre-staged in `ux0:android/`, the installer verifies their SHA-256 checksums and skips the Wi-Fi download.
4. **Non-Destructive Upgrades**:
   - Separating read-only `system.img`/`vendor.img` from `userdata.img` allows future updates to swap OS images and `zImage` in place without wiping user apps, games, or settings.
