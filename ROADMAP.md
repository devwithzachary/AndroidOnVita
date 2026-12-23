# AndroidOnVita Roadmap

This roadmap tracks completed bring-up work and the release plan from **`v0.1.0`** to a smooth, stable **`v1.0.0`** on **Android 8.1 Oreo (API 27) Go Edition (LineageOS 15.1)** across PlayStation Vita 1000 (OLED), PlayStation Vita 2000 (Slim LCD), and PlayStation TV (VTE-1000 HDMI), powered by **[LinuxOnVita](https://github.com/devwithzachary/LinuxOnVita)** (Linux 6.12).

> [!IMPORTANT]
> **Current Status: `v0.2.0` Released**
> `AndroidOnVita v0.2.0` builds on **`LinuxOnVita v2.1.0`** (Linux 6.12 low-latency kernel overhaul + `222 MHz` BUS + opt-in `500 MHz` CPU), delivering **`20 ms` median Launcher / `23-27 ms` median SystemUI** frame times, thread-local GLES/EGL, working `OMX` software audio decoders, pre-installed **Aurora Store** alongside **F-Droid**, `ISRG Root X1`/`X2` CAs, SHA-256 verified Wi-Fi downloads, configurable `2-8 GB` `userdata.img` sizing, and hardened SD2Vita storage validation. (Initial Android 10 Go bring-up is preserved in `archive/android-10-go/`.)

---

## `v0.1.0` to `v1.0.0` Release Pipeline

```mermaid
flowchart LR
    V01["v0.1.0 (Released)\nAndroid 8.1 Go + Zero-Copy\nCDRAM PRIME + F-Droid"] --> V02["v0.2.0 (Released)\nLinuxOnVita 2.1.0, OMX,\nAurora Store & SHA-256"]
    V02 --> V03["v0.3.0\nBluetooth, Pre-Installed Apps\n& Starter Pack"]
    V03 --> V04["v0.4.0\nUSB ADB/MTP, IMU Sensors\n& VitaSettings"]
    V04 --> V05["v0.5.0\nH.264 Decode, Deep Sleep\n& Thermal/Battery Safety"]
    V05 --> V09["v0.9.0\nVita 2000 Slim, PSTV\n& Pre-1.0 Cleanup"]
    V09 --> V10["v1.0.0 (Stable)\nSELinux Enforcing, Signing\n& Recovery Menu"]
```

---

## Completed Bring-Up Phases (`v0.1.0`)

| Phase | Status | Milestone Theme | Primary Deliverables |
| :--- | :--- | :--- | :--- |
| **Phase 0** | **Complete (`2.0.0`)** | **`LinuxOnVita v2.0.0` Hardware Baseline** | Native `WM1803E` + HDMI audio (`snd-soc-vita`), Syscon battery fuel gauge (`power_supply`), display sleep, and SGX543 3D GPU fixes in `../vita-linux`. |
| **Phase 1** | **Complete** | **Android Kernel Fragment & Init Boot** | `binderfs`, `sync_file`, `memfd` `ashmem` compatibility, and Stage-1 BusyBox loopback boot on Linux 6.12 with Wi-Fi ADB and diagnostics. |
| **Phase 2** | **Complete** | **Zero-Copy SGX543 Graphics Stack** | `hwcomposer.vita` (HWC2), `libEGL_vita` (SGX543 GLES 2.0), zero-copy CDRAM `DRM_PRIME` across `gralloc.default`/`libEGL_vita`/`hwcomposer.vita`, dirty-rect updates, and HWUI acceleration. |
| **Phase 3** | **Complete** | **Core Hardware HALs & Controls** | Marvell SD8787 Wi-Fi, TinyALSA audio (`WM1803E` + 3.5mm jack + HDMI), Battery HAL, Vita gamepad/touch mapping, Media volume default, Slim LCD PWM backlight, PS LED, and Power/Sleep HALs. |
| **Phase 4** | **Complete** | **De-Googled Stack & Performance Tuning** | `ro.config.low_ram=true`, LZ4 zRAM, AOT system app compilation, `userdata.img` writeback tuning (`2 GB` default), pre-installed **F-Droid**, and **optional microG** addon. |
| **Phase 5** | **Released (`v0.1.0`)** | **`AndroidOnVita.vpk` & Release Tooling** | Lightweight `AndroidOnVita.vpk` (~11 MB) with OS image status & resumable Wi-Fi downloader, plus standalone `system.img`/`vendor.img` and offline zip packaging. |

---

## Milestones to `v1.0.0`

| Version | Status | Focus | Key `LinuxOnVita` Dependency |
| :--- | :--- | :--- | :--- |
| **`v0.2.0`** | **Released** | Shared kernel perf/latency overhaul, `222 MHz` BUS & opt-in `500 MHz` CPU, thread-local GLES, `OMX` codecs, **Aurora Store**, CA certs/WebView, `userdata.img` progress & sizing picker, service trimming, `lmkd` tuning, SHA-256 VPK verification | `LinuxOnVita v2.1.0` kernel perf/overclock baseline (CPU `500 MHz`, `222 MHz` BUS, `PREEMPT`, `HRTIMERS`, MGLRU) |
| **`v0.3.0`** | **Next** | Bluetooth audio & controllers, app-specific GLES2 shader polish, NewPipe & Moonlight pre-installed, optional Starter Apps Pack, shared `ux0:` transfer folder, clean Reboot-to-VitaOS, one-tap diagnostics export | `LinuxOnVita v2.0.0` (`btmrvl_sdio` SD8787 coexistence) |
| **`v0.4.0`** | Planned | Wired USB ADB & MTP, 6-axis IMU/compass sensors HAL, `VitaSettings` app, virtual cursor & rear touchpad polish | `LinuxOnVita v2.1.0` (USB Gadget + `SceMotion` IMU) |
| **`v0.5.0`** | Planned | Hardware H.264 video decode (`OMX` over `v4l2_m2m`), full `PM_SUSPEND_MEM` deep sleep, thermal & low-battery safeguards | `LinuxOnVita v2.2.0` (Toshiba Venezia H.264 DSP) |
| **`v0.9.0`** | Planned | PS Vita 2000 (Slim LCD) & PlayStation TV (PSTV) validation, cross-model QA, and pre-1.0 cleanup | `LinuxOnVita v2.0.0+` (Vita 2000 PWM & PSTV HDMI/USB/Ethernet) |
| **`v1.0.0`** | Planned | SELinux enforcing, release signing keys, secure ADB toggle, `L + R` recovery menu, optional `MSIF`/camera/`DMAC` | `LinuxOnVita v2.3.0` (`MSIF`, `SceCamera`, `DMAC`, OLED calibration) |

---

### `v0.2.0` (Released) - Kernel Performance Overhaul, Visual Polish & Media Decoding
- **Shared `LinuxOnVita v2.1.0` kernel latency & memory overhaul**: Inherit `CONFIG_HIGH_RES_TIMERS=y`, `CONFIG_NO_HZ_IDLE=y`, `CONFIG_HZ_300=y`, `CONFIG_PREEMPT=y`, Multi-Gen LRU (`CONFIG_LRU_GEN=y`), `CONFIG_ZRAM_MULTI_COMP=y` (`LZ4` hot + `ZSTD` cold recompression), `CONFIG_CPU_FREQ_GOV_SCHEDUTIL=y`, `CONFIG_NET_SCH_FQ_CODEL=y` + `CONFIG_TCP_CONG_BBR=y`, `CONFIG_KERNEL_LZ4=y` (faster boot decompression), production debug removal (`MMC_DEBUG`/`DYNAMIC_DEBUG`/`SLUB_DEBUG`/`SCHED_DEBUG`, keeping `DEBUG_PREEMPT` off, `UNWINDER_ARM`), `CONFIG_THUMB2_KERNEL=y` evaluation, Syscon idle touch/button polling throttling (`vita-syscon-ts` during sleep), and Cortex-A9/PL310 errata & prefetch tuning.
- **Read-only image & kernel fragment optimization**: Switch `system.img`/`vendor.img` decompression to 4-core `CONFIG_SQUASHFS_DECOMP_MULTI_PERCPU=y`, evaluate **EROFS (LZ4)** for lower read amplification and faster cold app starts, and trim `configs/kernel/android.fragment` down to Android-only deltas (BinderFS, SELinux, netfilter, wakelocks) once shared capabilities (`PSI`, `PSTORE_RAM`, `CGROUPS`, `IPV6`, `OVERLAY_FS`, `FUSE_FS`, `SQUASHFS`, `SYNC_FILE`, `DMABUF_HEAPS`) move into `LinuxOnVita`'s base `vita_defconfig`.
- **`222 MHz` System BUS & opt-in `500 MHz` CPU overclock**: Pull in `LinuxOnVita v2.1.0`'s verified `222 MHz` System BUS clock and opt-in `500 MHz` (+12.5%) CPU operating point (and wire `500 MHz` into `power.vita` / future `VitaSettings`).
- **Thread-local GLES/EGL context isolation (`libvita_gles_core` / `libEGL_vita`)**: Replace the process-global `g_ctx` in `device/sony/vita/gles/vita_gles2.c` with thread-local (`__thread`) per-thread context state and safe DRM synchronization, fixing `SIGSEGV` crashes in `emit_draw_internal` (reproduced in Freebloks 3D) and context clobbering whenever an app runs both HWUI (`RenderThread`) and a `GLSurfaceView`/native GL thread (`GLThread`) in the same process.
- **Graphics glitch fixes**: Resolved Freebloks 3D `SIGSEGV`, NewPipe 16-bit striped scanline artifacts, and `SurfaceFlinger` sync warnings (`captureScreen: failed to dup sync khr object`). Remaining app-specific GLES2 shader fixes (Shattered Pixel Dungeon geometry distortion, RetroArch black menu, NewPipe flat thumbnails, and HWUI layer polish) are deferred to **`v0.3.0`**.
- **Moonlight launch timeout investigation**: Capture logcat on `com.limelight/com.limelight.PcView` and fix the >45 s `am start -W` hang observed during automated benchmarking.
- **`OMX` media codec registration**: Declare `android.hardware.media.omx@1.0` (`IOmx` / `IOmxStore`) in `device/sony/vita/manifest.xml` and ship `vndk_package` + `libstagefright_soft_*.vendor` so `OMX.google.*` decoders work for OGG ringtones, UI click sounds, and local media playback (fixes the 77x `audio/vorbis` and `audio/mpeg` `err 0xfffffffe` / `SoundPool` errors seen in Freebloks 3D and Shattered Pixel Dungeon on `v0.2.0-ALPHA2`; implemented in `v0.2.0-ALPHA3`, pending hardware re-verification).
- **Aurora Store pre-installed (de-Googled Play Store access)**: Bundle **Aurora Store** (`com.aurora.store`, FOSS client) alongside F-Droid so users can browse and install compatible `armeabi-v7a` Android 8.1 Play Store apps anonymously without Google Mobile Services.
- **Updated CA root certificates & WebView baseline**: `ISRG Root X1`/`X2` root CAs are bundled in `v0.2.0-ALPHA3` and LineageOS 15.1 already ships Chromium `138.0.7204.63` WebView to prevent HTTPS errors in Aurora Store, F-Droid, and embedded web views.
- **Smoother first-boot UX & `userdata.img` progress**: Show live Stage-1 splash progress (`0%` to `100%`) while creating `userdata.img`. (Setup Wizard streamlining moved to `v0.3.0`.)
- **Trim unused telephony & background services**: Strip remaining phone/SMS/NFC/printing/live-wallpaper/dream services to free LPDDR2 RAM and idle CPU on the 444 MHz Cortex-A9.
- **Memory & frame-time tuning**: Tune `lmkd` / `vmpressure` thresholds and keep profiling `dumpsys gfxinfo` across Launcher, SystemUI, Settings, and F-Droid to minimize jank and background reloads on 512 MB RAM.
- **Configurable `userdata.img` sizing & atomic checksum-verified upgrades**: Replace the fixed `2 GB` creation default with a `2 GB` / `3 GB` / `4 GB` / `6 GB` / `8 GB` picker in `AndroidOnVita.vpk` (with automatic FAT32 `< 4 GB` clamp in Stage-1 `init`) and verify `.sha256` checksums automatically via OpenSSL during `system.img`/`vendor.img` downloads.
- **Storage validation & Sony Memory Card gating (`v0.2.0-ALPHA1`)**: Enforce `3.0 GB+` free space before install, OS download, and boot (including Stage-1 `initramfs` `df` checks and clean failure handling), block official Sony Memory Cards (`xmc0:` and detected non-SD2Vita `ux0:`/`uma0:`) and internal flash (`ur0:`/`imc0:`) until Linux MSIF lands in `LinuxOnVita v2.3.0`, and route the Setup Wizard Finish step directly to **Download OS** when `system.img`/`vendor.img` are missing.

### `v0.3.0` - Bluetooth Audio, Controllers & Everyday Usability
- **App-specific GLES2 shader & HWUI polish (trace-driven)**: Use live runtime shader/draw dumps to fix Shattered Pixel Dungeon matrix/projection distortion, RetroArch black menu output, NewPipe thumbnail rendering, and remaining HWUI Quick Settings/dialog artifacts.
- **Software video surface rendering (`YV12` / `YCbCr_420_888` & 16-bit `RGB_565` expansion)**: Add planar YV12/YCbCr_420_888 allocation and conversion plus 16-bit RGB_565 expansion across `gralloc.default`, `hwcomposer.vita`, and `libEGL_vita` so `OMX.google.*` software video decoding works in video apps (such as PBS Kids, NewPipe, and WebView) ahead of `v0.5.0` hardware H.264 decode.
- **Bluetooth audio & controllers**: Resolve SD8787 `btmrvl_sdio` + `mwifiex_sdio` coexistence and enable Android Bluetooth (`bluetooth.default` + `android.hardware.bluetooth@1.0`) for wireless headphones and DualShock/HID controllers.
- **Pre-installed media & streaming essentials (NewPipe + Moonlight)**: Bake **NewPipe** (`org.schabi.newpipe`, ~16 MB) and **Moonlight** (`com.limelight`, ~10 MB) into `system.img` alongside F-Droid and Aurora Store (auto-fetched during `docker/scripts/build_android.sh`) so YouTube playback and PC game streaming work out of the box.
- **Optional Starter Apps Pack (`vita-starter-pack.tar.gz`)**: Build an optional first-boot `/data` auto-install archive (following the same opt-in pattern as `microg-addon.tar.gz`, downloadable/toggleable in `AndroidOnVita.vpk` or copied to `ux0:android/`) bundling larger open-source apps (**RetroArch 32-bit**, **VLC**, **Fennec**, **Termux**) so `system.img` stays lean and pack apps can be updated or uninstalled normally.
- **Shared `ux0:` transfer folder**: Expose `ux0:android/shared/` inside Android `/sdcard/` so users can transfer APKs, ROMs, and media via VitaShell or PC USB without needing Wi-Fi ADB or MTP.
- **Clean "Reboot to VitaOS" & safe shutdown**: Ensure the Android power menu and quick-reboot action flush `userdata.img`/`cache.img` cleanly via `sync` before resetting to avoid `ext4` recovery checks.
- **One-tap diagnostics export**: Add a simple helper to bundle `dmesg`, `logcat`, and `boot_diag.log` into `ux0:android/logs/` for easy tester bug reports.
- **Streamlined first-boot Setup Wizard**: Skip non-applicable phone/SIM/Emergency Call steps and optionally seed Wi-Fi settings from `wpa_supplicant.conf`.
- **System apps audit & Vita optimization pass**: Review pre-installed system apps (Trebuchet Launcher, SystemUI, Settings, LatinIME, Files, Gallery, WebView/Browser, F-Droid, Aurora Store) for RAM usage, frame times, background wakeups, and gamepad/touch ergonomics on 444 MHz / 512 MB hardware, tuning or replacing heavy components where beneficial.
- **Low-latency `AudioTrack` fast-mixer support**: Tune `audio_policy_configuration.xml` and `audio.primary.vita` buffer/period configuration so `AUDIO_OUTPUT_FLAG_FAST` is granted instead of falling back to 6144-frame latency (observed in RetroArch).
- **HAL & system log hygiene (`memtrack`, `lights`, `wifip2p`, `lmkd` memcg & kernel stat paths)**: Add a minimal `memtrack.vita` HAL (silencing `Couldn't load memtrack module` log spam and enabling GPU memory reporting in `dumpsys meminfo`), handle `LightsService` `LIGHT_ID_BUTTONS` (ID 2) cleanly, disable remaining `wifip2p`/WifiDisplay and `PhoneInterfaceManager` modem probes on Wi-Fi-only Vita, and silence `lmkd` `/dev/memcg/.../memory.soft_limit_in_bytes`, `cutils-trace`, `/proc/uid_time_in_state`, `/d/wakeup_sources`, and `/sys/kernel/ipv4/tcp_rmem_min` warnings.

### `v0.4.0` - Wired USB ADB/MTP, Motion Sensors & `VitaSettings`
- **Wired USB ADB & MTP**: Wire `LinuxOnVita v2.1.0` USB 2.0 Gadget (`ConfigFS` with `FunctionFS` / `CONFIG_USB_CONFIGFS_F_FS`) into Android USB modes for cable-based ADB debugging and MTP PC file transfer.
- **Motion sensors HAL (`sensors.vita`)**: Expose `LinuxOnVita v2.1.0` 6-axis `SceMotion` IMU + 3-axis compass (`IIO` / `evdev`) to Android for tilt/gyro games, compass, and optional auto-rotate.
- **`VitaSettings` system app**: Provide a lightweight device-settings app for CPU/power profiles (`111-500 MHz`), PS button LED behavior, rear touchpad mode, model-specific display options, and safe Reboot-to-VitaOS.
- **Handheld controls polish (virtual cursor & rear touchpad)**: Add an optional right-stick virtual mouse cursor and rear touchpad scroll/disable toggle (e.g. `Select + L/R` and `VitaSettings`) for portrait-designed or tiny-button Android apps.
- **In-place `userdata.img` storage expansion (`resize2fs`)**: Allow users to start with a smaller `userdata.img` (`2-3 GB`) and safely expand it in place later using `resize2fs` (aligned with `LinuxOnVita v2.2.0`), avoiding sparse-file overhead or corruption risk on exFAT/FAT32.

### `v0.5.0` - Hardware H.264 Video, Deep Sleep & Power Safety
- **Hardware H.264 decoding**: Integrate `LinuxOnVita v2.2.0` Toshiba Venezia `v4l2_m2m` (`/dev/video0`) into an Android `OMX` component for low-CPU 544p60/720p60 playback in video apps, WebView, and Moonlight.
- **True `PM_SUSPEND_MEM` standby**: Connect Android suspend/resume cleanly to kernel `PM_SUSPEND_MEM` (beyond panel `sleep_mode` blanking) for multi-day standby battery life and clean critical-battery shutdown.
- **Thermal & critical-battery safeguards**: Add automatic CPU thermal throttling under high Syscon temperatures and automatic clean `sync` + shutdown below `3%` battery to prevent `userdata.img` corruption.

### `v0.9.0` - Multi-Model Validation (PS Vita 2000 & PSTV) & Pre-1.0 Cleanup
- **PS Vita 2000 (Slim LCD)**: Verify runtime I2C1 `0x64` PWM brightness slider behavior on physical hardware and confirm PS Vita 1000 (OLED) and PSTV hide/ignore PWM brightness controls.
- **PlayStation TV (PSTV)**: Validate 1280x720p60 HDMI (`ADV7533`), HDMI digital audio, rear USB-A host HID/gamepads, `RTL8152` Ethernet, AC-powered / no-battery telemetry, and controller-only navigation.
- **Cross-model cleanup & regression pass**: Run the automated 10-app benchmark and bug-scan suite across PS Vita 1000 (OLED), PS Vita 2000 (Slim LCD), and PSTV (HDMI), remove leftover bring-up scaffolding, and close out final stability regressions before `v1.0.0`.

### `v1.0.0` - Stable Release Hardening
- **SELinux enforcing**: Collect `audit2allow` policies from hardware testing in `device/sony/vita/sepolicy/` and transition from `androidboot.selinux=permissive` to `enforcing`.
- **Signing keys & default security**: Generate persistent private Android release signing keys (stored outside git) so updates preserve user data and app signatures, and default to `ro.adb.secure=1` with Wi-Fi ADB exposed as an opt-in Developer Options toggle.
- **`L + R` Stage-1 recovery/updater menu**: Allow holding `L + R` at boot to update OS images, toggle optional microG, pull `ux0:android/logs/`, or start a rescue shell.
- **Optional `LinuxOnVita v2.3.0` hardware parity**: Support official Sony memory card boot (`MSIF`), front/rear cameras (`camera.vita`), SoC `DMAC` offload for lower-CPU SDIO/SPI/audio I/O, and Vita 1000 OLED sRGB color calibration.

---

## Dependencies on the `LinuxOnVita` Roadmap

`AndroidOnVita` shares its Linux 6.12 kernel, Device Tree blobs, baremetal loaders, and Vita hardware drivers directly with **[LinuxOnVita](https://github.com/devwithzachary/LinuxOnVita)**:

| `LinuxOnVita` Milestone | Upstream Kernel / Driver Deliverable | `AndroidOnVita` Consumer & Impact |
| :--- | :--- | :--- |
| **`v2.0.0`** (Active Base) | Merged `2.0.0` kernel branch + `btmrvl_sdio` SD8787 BT/Wi-Fi coexistence | Unblocks stable Bluetooth HAL (`v0.3.0`) without wedging `mwifiex_sdio` Wi-Fi. |
| **`v2.1.0`** | Shared kernel latency/MM overhaul (`PREEMPT`, `HRTIMERS`, MGLRU, parallel SquashFS) + `222 MHz` BUS & opt-in `500 MHz` CPU | Directly cuts Android UI/audio jitter, speeds up SquashFS `system.img` loads, reduces zRAM thrashing, and adds +12.5% CPU headroom (`v0.2.0`). |
| **`v2.1.0`** | 6-axis `SceMotion` IMU + 3-axis compass (`IIO` / `evdev`) | Enables Android `sensors.vita` HAL (`v0.4.0`) for gyro/tilt apps and compass. |
| **`v2.1.0`** | Vita USB 2.0 Gadget (`ConfigFS` + `FunctionFS` / `CONFIG_USB_CONFIGFS_F_FS` for RNDIS/NCM, MTP, ADB) + PSTV USB Host | Unlocks wired USB ADB and MTP file transfer (`v0.4.0`). |
| **`v2.2.0`** | Toshiba Venezia DSP `v4l2_m2m` stateful H.264 decoder (`/dev/video0`) | Enables Android `OMX` hardware video decode (`v0.5.0`) for YouTube, WebView video, and Moonlight. |
| **`v2.3.0`** | Official Sony Memory Card (`MSIF`), `SceCamera` V4L2 (`640x480@60`), SoC `DMAC`, OLED color matrix | Enables Sony card boot, `camera.vita` HAL, lower-CPU SDIO/audio I/O, and OLED sRGB calibration (`v1.0.0`). |

---

## Community & Feedback

* **Discord Community:** Join discussions and follow progress on [Discord](https://discord.gg/QdT9yCrKmV).
* **Issue Tracker:** Report issues or share ideas on the [GitHub Issue Tracker](https://github.com/devwithzachary/AndroidOnVita/issues).
* **Target Version Research:** Read the full technical rationale in [Android Target Version Research](docs/ANDROID_TARGET_RESEARCH.md).
