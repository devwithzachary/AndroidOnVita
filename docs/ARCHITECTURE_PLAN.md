# AndroidOnVita Architecture Plan

This document records the locked architectural decisions for `AndroidOnVita` before Phase 1 implementation begins (following `LinuxOnVita v2.0.0` completion).

---

## 1. Base OS & Userland Stack

- **Source Base**: **LineageOS 15.1** (Android 8.1 Oreo Go, API 27, `armeabi-v7a`, `ro.config.low_ram=true`). Initial Android 10 Go (LineageOS 17.1) bring-up is archived in `archive/android-10-go/`.
- **De-Googled Distribution**: Ship **F-Droid** and **optional microG** (with the required `frameworks/base` signature spoofing patch) and **no bundled Google Mobile Services (GMS)**.

---

## 2. Build Environment

- **Host Machine**: Local Linux laptop (32 GB RAM, 500+ GB free SSD).
- **Containerized Toolchain**: Pinned Docker build image targeting the LineageOS 15.1 / Android 8.1 toolchain (Ubuntu 20.04 base, OpenJDK 8, Python 2/3, and build utilities) with persistent host-mounted `sources/` and `ccache/` volumes.

---

## 3. Two-Stage Graphics Bring-Up

1. **Stage 2a - Fast Boot to UI (SwiftShader + `drm_hwcomposer`)**:
   - Bring up `SurfaceFlinger`, input, networking, audio, and battery telemetry first using **SwiftShader** (CPU OpenGL ES 2.0) + `drm_hwcomposer` (HWC2) over `vita-drm`.
   - Isolates Android framework/HAL issues from GPU driver porting.
2. **Stage 2b - Hardware 3D & UI (PowerVR SGX543MP4+)**:
   - Compile `LinuxOnVita`'s clean-room `libEGL` and `libGLESv2` against Android's Bionic libc.
   - Implement `gralloc` over `vita-drm` CDRAM GEM buffers, `ANativeWindow` (`dequeueBuffer`/`queueBuffer`), and `EGL_ANDROID_native_fence_sync` (`sync_file`) for hardware-accelerated `SurfaceFlinger` and legacy `HWUI` (`OpenGLRenderer`, up to OpenGL ES 2.0).

---

## 4. Single Shared Kernel Strategy

- Use `LinuxOnVita`'s **Linux 6.12** kernel and Vita hardware drivers (`v2.0.0+`) as the single canonical kernel tree (no diverging Android kernel fork).
- Layer an Android-specific kernel config fragment (`configs/kernel/android.fragment`) enabling:
  - `CONFIG_ANDROID_BINDER_IPC` and `CONFIG_ANDROID_BINDERFS`
  - `CONFIG_SYNC_FILE`
  - `CONFIG_BPF_SYSCALL` and `CONFIG_BPF_JIT`
  - `CONFIG_PSI`
  - `CONFIG_SQUASHFS_LZ4` / `CONFIG_EROFS_FS` and `CONFIG_F2FS_FS`
  - Required cgroup / netfilter options for Android 10 `init` and `netd`.

---

## 5. Dual-Boot & Storage Isolation (`LinuxOnVita` Coexistence)

Users must be able to run both `LinuxOnVita` and `AndroidOnVita` side-by-side on the same SD2Vita card without collisions:

- **Distinct VitaOS Title ID**: Use `ANDONVITA` for `AndroidOnVita.vpk` (distinct from `LNXONVITA`).
- **Isolated Storage Directory**: Store all Android boot files, images, and logs under `ux0:android/` (distinct from `ux0:linux/`).
- **VitaOS Partition Safety**: Android mounts only its own `ux0:android/*.img` files (`system.img`, `vendor.img`, `userdata.img`, `cache.img`) so VitaOS partitions and databases are never modified or indexed by Android MediaScanner.

---

## 6. Early Debugging (Pre-USB Gadget)

Until USB Gadget mode lands in `LinuxOnVita v2.1.0`:

- **ADB over Wi-Fi**: Enable TCP `5555` ADB automatically on early bring-up and debug builds once Marvell `mwifiex_sdio` connects.
- **Persistent Boot Log Capture**: Dump `dmesg` and `logcat` continuously to `ux0:android/logs/` (and expose a rescue SSH/console path in initramfs) so early boot hangs or crashes on physical Vita hardware can be diagnosed without a UART cable.

---

## 7. Handheld Ergonomics, Controls & Per-Model Behavior

- **Display & Orientation (`960x544`)**: Lock default handheld orientation to **landscape** and tune display density (`ro.sf.lcd_density` around `160-180` dpi) so Android dialogs, settings, and on-screen keyboards fit comfortably on a 544px-tall screen.
- **Physical Button Mapping**:
  - **PS Button**: Home (long-press for Recents).
  - **Select / On-screen Nav**: Back.
  - **Vol + / Vol -**: Android Media Volume.
  - **Power**: Short press for `PM_SUSPEND_MEM` sleep/wake; long press for Android Power menu.
  - **D-Pad, Dual Sticks, Face & Shoulder Buttons**: Standard Android Gamepad input mapping (plus optional pointer/touch modes).
- **Per-Model Hardware Detection**:
  - **PS Vita 1000 (OLED)**: Fixed Level 15 Gamma hardware brightness (hide/disable PWM backlight slider; support display blanking/sleep).
  - **PS Vita 2000 (Slim LCD)**: Wire Android `Light` HAL to I2C1 `0x64` PWM backlight controller.
  - **PlayStation TV (PSTV)**: 1280x720p60 HDMI (`ADV7533`), AC-powered / no-battery health reporting, no backlight control, and controller-first navigation.

---

## 8. Distribution Model

`AndroidOnVita` uses the split-image distribution and upgrade model documented in [Android Target Version Research](ANDROID_TARGET_RESEARCH.md#5-distribution--storage-architecture): lightweight `AndroidOnVita.vpk` (~15-25 MB), SquashFS/EROFS `system.img` + `vendor.img` (+ optional microG) on GitHub Releases, local `userdata.img` + `cache.img` generation, offline PC-transfer `.zip`, and non-destructive upgrades.

---

## 9. ROM Policy, System Integration & Safety

- **SELinux Bring-Up Policy**: Boot with `androidboot.selinux=permissive` during Phases 1-3 while collecting `audit2allow` policies in `device/sony/vita/sepolicy/`, then evaluate switching to `enforcing` for release.
- **Handheld / Tablet Profile (`no-telephony`)**: Strip Dialer, Messaging, RIL/Modem daemons, CarrierConfig, NFC, and live wallpapers to free ~40-80 MB of idle RAM and speed up boot.
- **Modern `armeabi-v7a` WebView & CA Certs**: Bundle an API 27-compatible `armeabi-v7a` SystemWebView and up-to-date CA root certificates.
- **Safe Reboot-to-VitaOS & `VitaSettings`**: Hook Android's reboot/shutdown path to cleanly unmount `userdata.img` / `cache.img` and flush SD2Vita before Syscon reset, and provide a lightweight `VitaSettings` system app (CPU profile `111-444 MHz`, PS LED mode, rear touchpad mode, Reboot to VitaOS).
- **System-as-Root `initramfs` & Recovery/Updater Chord**: Use a tiny Linux `initramfs` inside `zImage` that attaches `ux0:android/*.img` loopbacks and `switch_root`s into Android `/system/bin/init`, with a boot-time trigger chord (e.g. holding `L + R`) to enter the graphical recovery/updater menu (update OS images, toggle microG, pull `ux0:android/logs/`, or start rescue SSH).
- **Persistent Release Signing Keys**: Generate and store private Android release signing keys outside git (gitignored) from the first public release so future updates preserve user data and app signatures.

---

## 10. Repository & Build Structure

- **Lightweight Repository**: Never commit LineageOS source trees into `AndroidOnVita.git`. Store only `device/sony/vita/`, `manifests/` (`local_manifests`), `patches/lineage/`, `configs/kernel/android.fragment`, `initramfs/`, `app/`, and `docker/`, bind-mounting `device/sony/vita/` directly into `sources/lineage/device/sony/vita/` inside Docker.
- **Dual-Mode `LinuxOnVita` Kernel Sourcing**: Support reading from `../vita-linux` locally during active development while pinning a specific `LinuxOnVita` git tag (e.g. `v2.0.0`) for reproducible standalone builds.
- **Unified Hardware Model Property (`ro.vita.model`)**: Detect `1000`, `2000`, or `pstv` once from `/proc/device-tree/compatible` during early `init` and expose `ro.vita.model` as the single source of truth for all HALs and `VitaSettings`.
