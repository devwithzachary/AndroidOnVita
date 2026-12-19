#!/usr/bin/env bash
set -euo pipefail

echo "=== Syncing LineageOS 15.1 (Android 8.1 Go) Source Tree ==="

BUILD_DIR="/build"
LINEAGE_DIR="${BUILD_DIR}/sources/lineage"
MANIFEST_SRC="${BUILD_DIR}/manifests/vita.xml"

git config --global user.name "AndroidOnVita Builder"
git config --global user.email "builder@androidonvita.local"
git config --global color.ui false
git lfs install --skip-repo >/dev/null 2>&1 || true

mkdir -p "${LINEAGE_DIR}"
cd "${LINEAGE_DIR}"

if [ ! -d ".repo" ]; then
    echo "Initializing LineageOS 15.1 repo..."
    repo init -u https://github.com/LineageOS/android.git -b lineage-15.1 --depth=1 --no-clone-bundle --git-lfs </dev/null
fi

if [ -f "${MANIFEST_SRC}" ]; then
    mkdir -p ".repo/local_manifests"
    cp "${MANIFEST_SRC}" ".repo/local_manifests/vita.xml"
fi

echo "Running repo sync..."
repo sync -c --no-clone-bundle --no-tags --force-sync -j8

echo "Applying AndroidOnVita LineageOS patches..."
"${BUILD_DIR}/scripts/apply_lineage_patches.sh"

echo "=== LineageOS 15.1 Sync Complete ==="
