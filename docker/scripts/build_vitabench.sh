#!/usr/bin/env bash
set -euo pipefail

BUILD_DIR="/build"
LINEAGE_DIR="${BUILD_DIR}/sources/lineage"
OUT_APK="${BUILD_DIR}/output/VitaBench.apk"

mkdir -p "${BUILD_DIR}/output"

cd "${LINEAGE_DIR}"
set +u
source build/envsetup.sh
lunch lineage_vita-userdebug
mka VitaBench
set -u

SRC_APK="${LINEAGE_DIR}/out/target/product/vita/system/app/VitaBench/VitaBench.apk"
if [ ! -f "${SRC_APK}" ]; then
    echo "ERROR: Expected APK not found at ${SRC_APK}"
    exit 1
fi

cp "${SRC_APK}" "${OUT_APK}"
chmod 0644 "${OUT_APK}"
ls -lh "${OUT_APK}"
echo "=== VitaBench Build Complete ==="
