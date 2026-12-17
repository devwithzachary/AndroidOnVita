#!/usr/bin/env bash
set -euo pipefail

echo "=== Building LineageOS 17.1 (Android 10 Go) for PlayStation Vita ==="

BUILD_DIR="/build"
LINEAGE_DIR="${BUILD_DIR}/sources/lineage"
ANDROID_OUT="${BUILD_DIR}/output/ux0/android"

if [ ! -f "${LINEAGE_DIR}/build/envsetup.sh" ]; then
    echo "ERROR: LineageOS source tree not found at ${LINEAGE_DIR}. Run './build.sh sync' first."
    exit 1
fi

mkdir -p "${BUILD_DIR}/ccache" "${ANDROID_OUT}"

export LC_ALL=C
export _JAVA_OPTIONS="-Xmx4g"
export USE_CCACHE=1
export CCACHE_EXEC=/usr/bin/ccache
export CCACHE_DIR="${BUILD_DIR}/ccache"
ccache -M 50G || true

cd "${LINEAGE_DIR}"
set +u
source build/envsetup.sh
lunch lineage_vita-userdebug

echo "Building systemimage and vendorimage..."
mka systemimage vendorimage
set -u

PRODUCT_OUT="${LINEAGE_DIR}/out/target/product/vita"
for img in system.img vendor.img; do
    if [ ! -f "${PRODUCT_OUT}/${img}" ]; then
        echo "ERROR: Expected ${PRODUCT_OUT}/${img} was not produced!"
        exit 1
    fi
    cp "${PRODUCT_OUT}/${img}" "${ANDROID_OUT}/${img}"
    sha256sum "${ANDROID_OUT}/${img}" > "${ANDROID_OUT}/${img}.sha256"
done

ls -lh "${ANDROID_OUT}"
echo "=== LineageOS 17.1 Build Complete ==="
