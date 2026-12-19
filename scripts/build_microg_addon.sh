#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT_DIR}/output"
STAGE_DIR="$(mktemp -d)"
trap 'rm -rf "${STAGE_DIR}"' EXIT

PINNED_GMS_URL="https://github.com/microg/GmsCore/releases/download/v0.3.18.252432/com.google.android.gms-252432036.apk"
PINNED_VENDING_URL="https://github.com/microg/GmsCore/releases/download/v0.3.18.252432/com.android.vending-84022636.apk"

mkdir -p "${OUT_DIR}"

echo "=== Building Optional microG Addon Archive ==="

GMS_URL=""
VENDING_URL=""
if API_JSON=$(curl -fsSL https://api.github.com/repos/microg/GmsCore/releases/latest 2>/dev/null); then
    GMS_URL=$(printf '%s\n' "${API_JSON}" | grep -oE 'https://[^"]+com\.google\.android\.gms-[0-9]+\.apk' | head -n 1 || true)
    VENDING_URL=$(printf '%s\n' "${API_JSON}" | grep -oE 'https://[^"]+com\.android\.vending-[0-9]+\.apk' | head -n 1 || true)
fi

if [ -z "${GMS_URL}" ]; then
    GMS_URL="${PINNED_GMS_URL}"
fi
if [ -z "${VENDING_URL}" ]; then
    VENDING_URL="${PINNED_VENDING_URL}"
fi

echo "Downloading microG Services Core: ${GMS_URL}"
curl -fsSL -A "Mozilla/5.0" -o "${STAGE_DIR}/com.google.android.gms.apk" "${GMS_URL}"

echo "Downloading microG Companion / Store: ${VENDING_URL}"
curl -fsSL -A "Mozilla/5.0" -o "${STAGE_DIR}/com.android.vending.apk" "${VENDING_URL}"

cat << 'EOF' > "${STAGE_DIR}/README.txt"
AndroidOnVita Optional microG Addon
===================================

This archive is optional and is NOT bundled in system.img.

How to install on PS Vita:
1. Copy microg-addon.tar.gz to ux0:android/microg-addon.tar.gz on your Vita.
2. Boot AndroidOnVita normally.
3. On boot, AndroidOnVita automatically installs the APKs and grants
   FAKE_PACKAGE_SIGNATURE to com.google.android.gms and com.android.vending.

To uninstall later, uninstall microG Services and FakeStore from Android Settings
and remove ux0:android/microg-addon.tar.gz.
EOF

ARCHIVE_PATH="${OUT_DIR}/microg-addon.tar.gz"
tar -C "${STAGE_DIR}" -czf "${ARCHIVE_PATH}" com.google.android.gms.apk com.android.vending.apk README.txt
(cd "${OUT_DIR}" && sha256sum "microg-addon.tar.gz" > "microg-addon.tar.gz.sha256")

ls -lh "${ARCHIVE_PATH}" "${ARCHIVE_PATH}.sha256"
echo "=== microG Addon Build Complete ==="
