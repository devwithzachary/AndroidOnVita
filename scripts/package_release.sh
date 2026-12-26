#!/usr/bin/env bash
set -euo pipefail

if [ $# -lt 1 ]; then
    echo "Usage: $0 <version> (for example: 0.1.0-BETA-1 or 0.1.0)"
    exit 1
fi

VERSION="$1"
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT_DIR}/output"
ANDROID_OUT="${OUT_DIR}/ux0/android"
RELEASE_DIR="${OUT_DIR}/release"
VPK_PATH="${OUT_DIR}/AndroidOnVita.vpk"

mkdir -p "${RELEASE_DIR}"

for req in \
    "${VPK_PATH}" \
    "${ANDROID_OUT}/system.img" \
    "${ANDROID_OUT}/vendor.img" \
    "${ANDROID_OUT}/zImage" \
    "${ANDROID_OUT}/vita.dtb" \
    "${ANDROID_OUT}/payload.bin" \
    "${ANDROID_OUT}/baremetal-loader.skprx" \
    "${ANDROID_OUT}/wpa_supplicant.conf"; do
    if [ ! -f "${req}" ]; then
        echo "ERROR: Missing required build artifact: ${req}"
        exit 1
    fi
done

# Enforce lightweight VPK rule: never bundle system.img or vendor.img inside .vpk
if unzip -l "${VPK_PATH}" | grep -qE '(system|vendor)\.img'; then
    echo "ERROR: ${VPK_PATH} must not bundle system.img or vendor.img!"
    exit 1
fi

# Enforce Wi-Fi privacy guarantee: never bundle real credentials
if ! grep -q 'ssid="YourWiFiNetworkName"' "${ANDROID_OUT}/wpa_supplicant.conf" || \
   ! grep -q 'psk="YourWiFiPassword"' "${ANDROID_OUT}/wpa_supplicant.conf"; then
    echo "ERROR: ${ANDROID_OUT}/wpa_supplicant.conf does not match the blank template!"
    exit 1
fi

echo "=== Staging Release Assets (${VERSION}) ==="
cp "${VPK_PATH}" "${RELEASE_DIR}/AndroidOnVita.vpk"
cp "${ANDROID_OUT}/system.img" "${RELEASE_DIR}/system.img"
cp "${ANDROID_OUT}/vendor.img" "${RELEASE_DIR}/vendor.img"

if [ -f "${OUT_DIR}/microg-addon.tar.gz" ]; then
    cp "${OUT_DIR}/microg-addon.tar.gz" "${RELEASE_DIR}/microg-addon.tar.gz"
fi
if [ -f "${OUT_DIR}/vita-starter-pack.tar.gz" ]; then
    cp "${OUT_DIR}/vita-starter-pack.tar.gz" "${RELEASE_DIR}/vita-starter-pack.tar.gz"
fi

(
    cd "${RELEASE_DIR}"
    sha256sum AndroidOnVita.vpk > AndroidOnVita.vpk.sha256
    sha256sum system.img > system.img.sha256
    sha256sum vendor.img > vendor.img.sha256
    if [ -f microg-addon.tar.gz ]; then
        sha256sum microg-addon.tar.gz > microg-addon.tar.gz.sha256
    fi
    if [ -f vita-starter-pack.tar.gz ]; then
        sha256sum vita-starter-pack.tar.gz > vita-starter-pack.tar.gz.sha256
    fi
)

STAGE_ZIP_DIR="$(mktemp -d)"
trap 'rm -rf "${STAGE_ZIP_DIR}"' EXIT

mkdir -p "${STAGE_ZIP_DIR}/android"
cp "${VPK_PATH}" "${STAGE_ZIP_DIR}/AndroidOnVita.vpk"

for f in \
    zImage \
    vita.dtb \
    vita1000.dtb \
    vita2000.dtb \
    pstv.dtb \
    baremetal-loader.skprx \
    baremetal-loader_360.skprx \
    payload.bin \
    system.img \
    system.img.sha256 \
    vendor.img \
    vendor.img.sha256 \
    wpa_supplicant.conf; do
    if [ -f "${ANDROID_OUT}/${f}" ]; then
        cp "${ANDROID_OUT}/${f}" "${STAGE_ZIP_DIR}/android/${f}"
    fi
done

cat << EOF > "${STAGE_ZIP_DIR}/INSTALL.txt"
AndroidOnVita ${VERSION} - Offline Installation Guide
======================================================

Option A: Lightweight VPK + Online Download
1. Transfer AndroidOnVita.vpk to your PS Vita and install it via VitaShell.
2. Launch AndroidOnVita and follow the Setup Wizard to install boot files.
3. Select Download OS to fetch system.img and vendor.img over Wi-Fi.

Option B: Offline PC/SD Card Transfer (This Archive)
1. Install AndroidOnVita.vpk via VitaShell.
2. Copy the entire android/ folder from this archive to ux0:android/ on your PS Vita.
3. (Optional) To add microG, copy microg-addon.tar.gz to ux0:android/ before booting.
4. (Optional) To auto-install RetroArch, VLC, Fennec, and Termux, copy vita-starter-pack.tar.gz to ux0:android/ before booting.
5. Launch AndroidOnVita and select Boot Android.

Notes:
- userdata.img and cache.img are created automatically on first boot.
- Keep your Wi-Fi credentials private; only a blank template wpa_supplicant.conf is included.
EOF

ZIP_NAME="AndroidOnVita-release-${VERSION}.zip"
rm -f "${RELEASE_DIR}/${ZIP_NAME}" "${RELEASE_DIR}/${ZIP_NAME}.sha256"
(
    cd "${STAGE_ZIP_DIR}"
    if command -v zip >/dev/null 2>&1; then
        zip -r -q "${RELEASE_DIR}/${ZIP_NAME}" .
    else
        python3 -c '
import os, sys, zipfile
out_zip = sys.argv[1]
with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
    for root, dirs, files in os.walk("."):
        for fn in sorted(files):
            p = os.path.join(root, fn)
            zf.write(p, os.path.relpath(p, "."))
' "${RELEASE_DIR}/${ZIP_NAME}"
    fi
)
(
    cd "${RELEASE_DIR}"
    sha256sum "${ZIP_NAME}" > "${ZIP_NAME}.sha256"
)

ls -lh "${RELEASE_DIR}"
echo "=== Release Packaging Complete ==="
