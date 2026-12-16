#!/usr/bin/env bash
set -euo pipefail

echo "=== Syncing LineageOS 17.1 (Android 10) Source Tree ==="

BUILD_DIR="/build"
LINEAGE_DIR="${BUILD_DIR}/sources/lineage"
MANIFEST_SRC="${BUILD_DIR}/manifests/vita.xml"

mkdir -p "${LINEAGE_DIR}"
cd "${LINEAGE_DIR}"

if [ ! -d ".repo" ]; then
    echo "Initializing LineageOS 17.1 repo..."
    repo init -u https://github.com/LineageOS/android.git -b lineage-17.1 --depth=1 --git-lfs
fi

if [ -f "${MANIFEST_SRC}" ]; then
    mkdir -p ".repo/local_manifests"
    cp "${MANIFEST_SRC}" ".repo/local_manifests/vita.xml"
fi

echo "Running repo sync..."
repo sync -c --no-clone-bundle --no-tags -j"$(nproc)"

echo "=== LineageOS 17.1 Sync Complete ==="
