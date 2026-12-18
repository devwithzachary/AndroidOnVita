# Android 10 Go (LineageOS 17.1) Bring-Up Archive

This directory preserves the complete **Android 10 (API 29) Go Edition / LineageOS 17.1** bring-up work, device tree, patches, and build scripts for PlayStation Vita.

## What Was Verified on Physical PS Vita 1000 Hardware

- **Linux 6.12 Kernel + Stage-1 Initramfs**: Shared `LinuxOnVita v2.0.0` kernel, `binderfs`, `memfd_create()`, LZ4 zRAM (`384 MB`), journaled `ext4` `userdata.img` / `cache.img`, and animated MD3 boot splash (`vita-android-splash`).
- **Display & GPU (`hwcomposer.vita` + `libEGL_vita.so`)**: Clean-room HWC2 compositor (`DRM_IOCTL_VITA_SUBMIT_3D` + PTLA partial-rect uploads + non-blocking KMS page flips at 60 Hz) and PowerVR SGX543MP4+ OpenGL ES 2.0 (`222 MHz`) verified working.
- **Networking & Debugging**: Marvell 88W8787 Wi-Fi (`mlan0` via `mwifiex_sdio`, disabling `btmrvl_sdio` probe until Phase 3 BT HAL) connected stably to WPA2 networks with live Wi-Fi ADB (`adbd` on port `5555`).
- **Input**: Syscon touchscreen (`960x544`) and physical gamepad/navigation buttons (`PlayStation Vita Buttons (Syscon)`).

## Measured Hardware Profiling & Why We Moved to Android 8.1 Go

Live Wi-Fi ADB profiling on the physical PS Vita (`444 MHz` quad-core Cortex-A9, `512 MB` LPDDR2 + `128 MB` CDRAM) showed:

1. **Java UI Layout Bottleneck at 444 MHz**: Even after AOT `speed` native compilation (`Settings.odex` compiled from `137 KB` to `14 MB`, reducing `Settings` CPU time from `41s` to `13s`), dirty-rect HWC2 optimization (reducing `hwcomposer.vita` from `37.7%` to `2.7%` CPU), and disabling 13 background bloat packages, `Trebuchet` / `OpenGLRenderer` still spent `200-823 ms` per frame purely in Java `PerformTraversals` UI layout/measure before drawing began.
2. **SkiaGL Procedural Shaders vs. Clean-Room SGX543 GLES 2.0**: Android 10's `HWUI` `SkiaGL` pipeline generates procedural 2D GLSL shaders (`sk_RTAdjust`, `mat3` affine transforms, SDF rounded rects) that require a full general-purpose GLSL ES 1.00 compiler (vertex + fragment) for USSE2. Without `sk_RTAdjust`, UI quads rendered in the wrong NDC quadrant, while CPU-only Skia fallback (`ro.vita.hwui.software=true`) left `960x544` rasterization on the `444 MHz` CPU.

## Decision: Pivot to Android 8.1 Oreo Go Edition (LineageOS 15.1, API 27)

Moving the Android userland target to **Android 8.1 Go (LineageOS 15.1)** keeps our entire proven **Linux 6.12 kernel, `zImage`, `AndroidOnVita.vpk`, `hwcomposer.vita`, `libEGL_vita.so`, and Marvell Wi-Fi stack** while gaining:
- Roughly half the `system_server`, `SystemUI`, and `Settings` Java/memory overhead for 512 MB / 444 MHz hardware.
- Android 8.1's legacy `HWUI` `OpenGLRenderer`, which uses a small, fixed set of simple GLSL shaders that can be accelerated cleanly on `libEGL_vita.so`.
