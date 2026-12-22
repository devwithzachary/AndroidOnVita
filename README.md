# AndroidOnVita

[![PS Vita](https://img.shields.io/badge/Platform-PlayStation%20Vita-blue.svg)](https://en.wikipedia.org/wiki/PlayStation_Vita)
[![Android](https://img.shields.io/badge/Android-8.1%20Go%20Edition-3DDC84.svg?logo=android&logoColor=white)](docs/ANDROID_TARGET_RESEARCH.md)
[![Release](https://img.shields.io/badge/Release-v0.2.0-3DDC84.svg)](https://github.com/devwithzachary/AndroidOnVita/releases/tag/v0.2.0)
[![Discord](https://img.shields.io/badge/Discord-Join%20Community-5865F2.svg?logo=discord&logoColor=white)](https://discord.gg/QdT9yCrKmV)
[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](LICENSE)

Run **Android 8.1 Oreo (Go Edition)** on a modded PlayStation Vita or PlayStation TV, powered by **[LinuxOnVita](https://github.com/devwithzachary/LinuxOnVita)**.

<p align="center">
  <img src="docs/images/vita_running_android.png" alt="PlayStation Vita 1000 running AndroidOnVita" width="760">
</p>

> [!NOTE]
> **Current Release: `v0.2.0`**
> Android 8.1 boots straight from an app on your Vita home screen with smooth menus, hardware-accelerated graphics, touchscreen and button controls, Wi-Fi, speaker and headphone audio, battery and charging status, and sleep and wake support. **F-Droid** and **Aurora Store** are pre-installed so you can get apps without Google Play Services, and an optional **microG** add-on is available if you need extra compatibility. Earlier Android 10 experiments are kept in [archive/android-10-go/](archive/android-10-go/README.md).

---

## What You Need

- A modded PlayStation Vita running [HENlo](https://vita.hacks.guide/using-henlo), HENkaku, or Enso (3.60 or 3.65).
- An **SD2Vita** adapter (`ux0:` or `uma0:`) with at least **4 GB of free space** for the default 3 GB Android data size (pick more space if you choose 4 GB, 6 GB, or 8 GB).
- **Official Sony memory cards** and **internal Vita storage** are not supported yet.
- Your Vita games, saves, and settings stay untouched. Everything Android uses lives inside `ux0:android/` on your SD card.

---

## How to Install (`v0.2.0`)

### Option A: Easy Wi-Fi Install (Recommended)
1. Download `AndroidOnVita.vpk` from the [GitHub Releases](https://github.com/devwithzachary/AndroidOnVita/releases/tag/v0.2.0) page and install it using VitaShell.
2. Open **AndroidOnVita** from your Vita home screen and follow the setup wizard to install the startup files. Use `L`, `R`, or touch to choose how much space to give Android for apps and data (`2 GB` to `8 GB`, default `3 GB`).
3. Select **Download OS** to download the Android files over Wi-Fi. Downloads automatically resume if interrupted and verify each file when finished.
4. Select **Boot Android**. The first boot takes 1 to 2 minutes to create your data storage with a live progress percentage on screen. When the Android setup wizard appears, wait a minute or two before tapping through so background setup can finish.

### Option B: Offline PC Install
1. Download `AndroidOnVita-release-0.2.0.zip` from [GitHub Releases](https://github.com/devwithzachary/AndroidOnVita/releases/tag/v0.2.0) and extract it on your computer.
2. Install `AndroidOnVita.vpk` on your Vita using VitaShell.
3. Copy the extracted `android/` folder to `ux0:android/` on your SD2Vita card.
4. *(Optional)* Copy `microg-addon.tar.gz` into `ux0:android/` before booting if you want microG installed automatically.
5. Open **AndroidOnVita** and select **Boot Android**.

### Upgrading from `0.1.0`
Your installed apps, settings, and saved Wi-Fi networks are kept in `ux0:android/userdata.img`. Only delete `userdata.img` if you want a fresh start or a larger data size.

1. Install the new `AndroidOnVita.vpk` over your existing app using VitaShell.
2. Open **AndroidOnVita** and choose **Update & Boot** (or run the Setup Wizard) to update the startup files.
3. Update the Android system files:
   - **Online:** Delete the old `ux0:android/system.img` and `ux0:android/vendor.img` in VitaShell, then select **Download OS** in AndroidOnVita.
   - **Offline:** Copy `android/system.img` and `android/vendor.img` from `AndroidOnVita-release-0.2.0.zip` into `ux0:android/`, overwriting the old files.
4. Select **Boot Android**.

---

## What Works (`v0.2.0`)

| Feature | Status | Planned Update |
| :--- | :--- | :--- |
| **Android 8.1 Interface & Performance** | Working (smooth menus, faster app launches) | Ongoing polish |
| **Screen & 2D/3D Graphics** | Working (some games and thumbnails still have visual glitches) | `v0.3.0` |
| **Touchscreen & Vita Buttons** | Working (landscape mode, volume buttons control media) | `v0.1.0` |
| **Wi-Fi** | Working | `v0.1.0` |
| **Speakers, Headphones & Audio** | Working (music, game audio, and sound effects) | `v0.2.0` |
| **Battery & Charging Display** | Working (percentage and charging status) | `v0.1.0` |
| **App Stores (F-Droid & Aurora Store)** | Pre-installed (plus optional microG add-on) | `v0.2.0` |
| **Sleep, Wake & Screen Brightness** | Working on Vita 1000 OLED; Vita 2000 brightness ready to test | `v0.9.0` |
| **PlayStation TV (HDMI, USB, Ethernet)** | Ready to test | `v0.9.0` |
| **Bluetooth Audio & Controllers** | Planned | `v0.3.0` |
| **USB File Transfer & Motion Sensors** | Planned | `v0.4.0` |
| **Hardware Video Playback** | Planned | `v0.5.0` |
| **Official Sony Memory Cards & Cameras** | Planned | `v1.0.0` |

> [!NOTE]
> Adjustable screen brightness is only supported on **PS Vita 2000 (Slim)** consoles. **PS Vita 1000 (OLED)** uses fixed screen brightness (turning the screen off and on for sleep still works), and **PlayStation TV** uses your TV or monitor's brightness settings.

---

## More Information

- **[Roadmap](ROADMAP.md)** - What is planned from `v0.2.0` through `v1.0.0`.
- **[Changelog](CHANGELOG.md)** - Plain-language notes for every release.
- **[Why Android 8.1](docs/ANDROID_TARGET_RESEARCH.md)** - Why Android 8.1 Go Edition was chosen over newer versions.
- **[Architecture Notes](docs/ARCHITECTURE_PLAN.md)** - Design overview for contributors.
- **[AI Usage Policy](AI.md)** - Guidelines for contributing to the project.

<details>
<summary>Building from source (for developers)</summary>

```bash
./build.sh image         # Build Docker build environments
./build.sh initramfs     # Build Stage-1 startup image
./build.sh kernel        # Build Linux 6.12 kernel
./build.sh loaders       # Build Vita loaders and AndroidOnVita.vpk
./build.sh sync          # Sync Android source tree and apply patches
./build.sh android       # Build Android system and vendor images
./build.sh microg        # Build optional microG add-on archive
./build.sh release 0.2.0 # Package release files and offline archive
```

</details>

---

## Credits

AndroidOnVita is built on work from the PS Vita homebrew and Linux community:

- **[LinuxOnVita](https://github.com/devwithzachary/LinuxOnVita)** - Linux port, graphics, audio, battery, and boot stack.
- **[incognitojam](https://github.com/incognitojam)** - Modern Linux port for PS Vita.
- **[xerpi (Sergi Granell)](https://github.com/xerpi)** - Original Linux on PS Vita pioneer.
- **[DvaMishkiLapa](https://github.com/DvaMishkiLapa)** - Linux loader plugin foundation.
- **[Team Molecule & taiHEN](https://github.com/henkaku)** - HENkaku and taiHEN framework.
- **[VitaSDK](https://vitasdk.org/)** - Open-source PlayStation Vita SDK.

---

## Community & Support

Have questions, want help setting up, or want to follow progress? Join the **[Discord Community](https://discord.gg/QdT9yCrKmV)**.

Please read our **[AI Usage Policy](AI.md)** before submitting pull requests.

<div align="center">
  <a href="https://www.patreon.com/DevWithZachary"><img src="https://img.shields.io/badge/Patreon-Become%20a%20Patron-F96854.svg?logo=patreon&logoColor=white&style=for-the-badge" alt="Patreon" /></a>
  &nbsp;
  <a href="https://www.buymeacoffee.com/devwithzachary"><img src="https://img.shields.io/badge/Buy%20Me%20a%20Coffee-Tip%20the%20Dev-FFDD00.svg?logo=buymeacoffee&logoColor=black&style=for-the-badge" alt="Buy Me a Coffee" /></a>
</div>

---

## License

AndroidOnVita is licensed under the [GNU General Public License v3.0](LICENSE) (GPL-3.0). Upstream projects keep their own licenses.
