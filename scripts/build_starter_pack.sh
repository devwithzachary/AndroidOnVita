#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT_DIR}/output"
APPS_DIR="${OUT_DIR}/test-apps"
STAGE_DIR="$(mktemp -d)"
trap 'rm -rf "${STAGE_DIR}"' EXIT

mkdir -p "${OUT_DIR}"

echo "=== Building Optional Starter Apps Pack ==="

MISSING=0
for src in retroarch.apk vlc.apk browser.apk termux.apk; do
    if [ ! -f "${APPS_DIR}/${src}" ]; then
        MISSING=1
        break
    fi
done

if [ "${MISSING}" -eq 1 ]; then
    echo "One or more starter APKs missing from ${APPS_DIR}; fetching test app pack..."
    python3 "${ROOT_DIR}/scripts/fetch_test_apps.py"
fi

cp "${APPS_DIR}/retroarch.apk" "${STAGE_DIR}/retroarch.apk"
cp "${APPS_DIR}/vlc.apk" "${STAGE_DIR}/vlc.apk"
cp "${APPS_DIR}/browser.apk" "${STAGE_DIR}/fennec.apk"
cp "${APPS_DIR}/termux.apk" "${STAGE_DIR}/termux.apk"
chmod 0644 "${STAGE_DIR}"/*.apk

cat << 'EOF' > "${STAGE_DIR}/README.txt"
AndroidOnVita Optional Starter Apps Pack
========================================

This archive is optional and is NOT bundled in system.img.
Included apps:
- RetroArch 32-bit (retroarch.apk)
- VLC for Android (vlc.apk)
- Fennec F-Droid Browser (fennec.apk)
- Termux (termux.apk)

How to install on PS Vita:
1. Copy vita-starter-pack.tar.gz to ux0:android/vita-starter-pack.tar.gz on your Vita.
2. Boot AndroidOnVita normally.
3. On boot, AndroidOnVita automatically installs the APKs into /data so they
   can be updated or uninstalled like normal apps.

To remove any of these apps later, uninstall them from Android Settings
and delete ux0:android/vita-starter-pack.tar.gz.
EOF

ARCHIVE_PATH="${OUT_DIR}/vita-starter-pack.tar.gz"
GZIP=-1 tar -C "${STAGE_DIR}" -czf "${ARCHIVE_PATH}" \
    retroarch.apk vlc.apk fennec.apk termux.apk README.txt
(cd "${OUT_DIR}" && sha256sum "vita-starter-pack.tar.gz" > "vita-starter-pack.tar.gz.sha256")

ls -lh "${ARCHIVE_PATH}" "${ARCHIVE_PATH}.sha256"
echo "=== Starter Apps Pack Build Complete ==="
