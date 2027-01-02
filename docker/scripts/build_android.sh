#!/usr/bin/env bash
set -euo pipefail

echo "=== Building LineageOS 15.1 (Android 8.1 Go) for PlayStation Vita ==="

BUILD_DIR="/build"
LINEAGE_DIR="${BUILD_DIR}/sources/lineage"
ANDROID_OUT="${BUILD_DIR}/output/ux0/android"

if [ ! -f "${LINEAGE_DIR}/build/envsetup.sh" ]; then
    echo "ERROR: LineageOS source tree not found at ${LINEAGE_DIR}. Run './build.sh sync' first."
    exit 1
fi

mkdir -p "${BUILD_DIR}/ccache" "${ANDROID_OUT}"

export LC_ALL=C
export _JAVA_OPTIONS="-Xmx12g"
export ANDROID_JACK_VM_ARGS="-Dfile.encoding=UTF-8 -XX:+TieredCompilation -Xmx12G"
export JACK_SERVER_VM_ARGUMENTS="-Dfile.encoding=UTF-8 -XX:+TieredCompilation -Xmx12G"
export USE_CCACHE=1
export CCACHE_EXEC=/usr/bin/ccache
export CCACHE_DIR="${BUILD_DIR}/ccache"
export CCACHE_COMPRESS=1
export CCACHE_COMPRESSLEVEL=1
export MAKEFLAGS="-j$(nproc)"
ccache -M 50G || true

# Ensure Marvell 88W8787 firmware is staged for vendorimage (gitignored *.bin)
FW_SRC="${BUILD_DIR}/output/initramfs-stage/lib/firmware/mrvl/sd8787_uapsta.bin"
FW_DST="${BUILD_DIR}/device/sony/vita/firmware/mrvl/sd8787_uapsta.bin"
if [ ! -f "${FW_DST}" ] && [ -f "${FW_SRC}" ]; then
    mkdir -p "$(dirname "${FW_DST}")"
    cp "${FW_SRC}" "${FW_DST}"
fi

# Ensure official signed F-Droid APK is staged for systemimage (gitignored *.apk)
FDROID_APK="${BUILD_DIR}/device/sony/vita/prebuilt/fdroid/F-Droid.apk"
if [ ! -f "${FDROID_APK}" ]; then
    mkdir -p "$(dirname "${FDROID_APK}")"
    echo "Downloading official F-Droid.apk..."
    if ! curl -fsSL -o "${FDROID_APK}" https://f-droid.org/F-Droid.apk; then
        echo "ERROR: Failed to download F-Droid.apk and no local copy exists at ${FDROID_APK}"
        exit 1
    fi
fi

# Ensure official signed Aurora Store APK is staged for systemimage (gitignored *.apk)
AURORA_APK="${BUILD_DIR}/device/sony/vita/prebuilt/aurorastore/AuroraStore.apk"
if [ ! -f "${AURORA_APK}" ]; then
    mkdir -p "$(dirname "${AURORA_APK}")"
    AURORA_VC="$(curl -fsSL https://f-droid.org/api/v1/packages/com.aurora.store 2>/dev/null | sed -n 's/.*"suggestedVersionCode":\([0-9]*\).*/\1/p' | head -n 1 || true)"
    [ -n "${AURORA_VC}" ] || AURORA_VC="76"
    AURORA_URL="https://f-droid.org/repo/com.aurora.store_${AURORA_VC}.apk"
    echo "Downloading official AuroraStore.apk (${AURORA_URL})..."
    if ! curl -fsSL -o "${AURORA_APK}" "${AURORA_URL}"; then
        if ! curl -fsSL -o "${AURORA_APK}" "https://f-droid.org/repo/com.aurora.store_76.apk"; then
            echo "ERROR: Failed to download AuroraStore.apk and no local copy exists at ${AURORA_APK}"
            exit 1
        fi
    fi
fi

# Ensure official signed NewPipe APK is staged for systemimage (gitignored *.apk)
NEWPIPE_APK="${BUILD_DIR}/device/sony/vita/prebuilt/newpipe/NewPipe.apk"
if [ ! -f "${NEWPIPE_APK}" ]; then
    mkdir -p "$(dirname "${NEWPIPE_APK}")"
    if [ -f "${BUILD_DIR}/output/test-apps/newpipe.apk" ]; then
        cp "${BUILD_DIR}/output/test-apps/newpipe.apk" "${NEWPIPE_APK}"
        chmod 0644 "${NEWPIPE_APK}"
    else
        NEWPIPE_URL="$(curl -fsSL https://api.github.com/repos/TeamNewPipe/NewPipe/releases/latest 2>/dev/null | grep -oE 'https://[^"]+NewPipe_v[0-9.]+\.apk' | head -n 1 || true)"
        if [ -n "${NEWPIPE_URL}" ] && curl -fsSL -o "${NEWPIPE_APK}" "${NEWPIPE_URL}"; then
            chmod 0644 "${NEWPIPE_APK}"
        else
            NEWPIPE_VC="$(curl -fsSL https://f-droid.org/api/v1/packages/org.schabi.newpipe 2>/dev/null | sed -n 's/.*"suggestedVersionCode":\([0-9]*\).*/\1/p' | head -n 1 || true)"
            if [ -n "${NEWPIPE_VC}" ] && curl -fsSL -o "${NEWPIPE_APK}" "https://f-droid.org/repo/org.schabi.newpipe_${NEWPIPE_VC}.apk"; then
                chmod 0644 "${NEWPIPE_APK}"
            else
                echo "ERROR: Failed to stage NewPipe.apk and no local copy exists at ${NEWPIPE_APK}"
                exit 1
            fi
        fi
    fi
fi

# Ensure official signed Moonlight APK is staged for systemimage (gitignored *.apk)
MOONLIGHT_APK="${BUILD_DIR}/device/sony/vita/prebuilt/moonlight/Moonlight.apk"
if [ ! -f "${MOONLIGHT_APK}" ]; then
    mkdir -p "$(dirname "${MOONLIGHT_APK}")"
    if [ -f "${BUILD_DIR}/output/test-apps/moonlight.apk" ]; then
        cp "${BUILD_DIR}/output/test-apps/moonlight.apk" "${MOONLIGHT_APK}"
        chmod 0644 "${MOONLIGHT_APK}"
    else
        MOONLIGHT_URL="$(curl -fsSL https://api.github.com/repos/moonlight-stream/moonlight-android/releases/latest 2>/dev/null | grep -oE 'https://[^"]+app-nonRoot-release\.apk' | head -n 1 || true)"
        if [ -z "${MOONLIGHT_URL}" ]; then
            MOONLIGHT_URL="$(curl -fsSL https://api.github.com/repos/moonlight-stream/moonlight-android/releases/latest 2>/dev/null | grep -oE 'https://[^"]+\.apk' | head -n 1 || true)"
        fi
        if [ -n "${MOONLIGHT_URL}" ] && curl -fsSL -o "${MOONLIGHT_APK}" "${MOONLIGHT_URL}"; then
            chmod 0644 "${MOONLIGHT_APK}"
        else
            echo "ERROR: Failed to stage Moonlight.apk and no local copy exists at ${MOONLIGHT_APK}"
            exit 1
        fi
    fi
fi

cd "${LINEAGE_DIR}"
set +u
source build/envsetup.sh
lunch lineage_vita-userdebug

echo "Building systemimage, vendorimage, and simg2img..."
mka systemimage vendorimage simg2img
set -u

PRODUCT_OUT="${LINEAGE_DIR}/out/target/product/vita"
for img in system.img vendor.img; do
    if [ ! -f "${PRODUCT_OUT}/${img}" ]; then
        echo "ERROR: Expected ${PRODUCT_OUT}/${img} was not produced!"
        exit 1
    fi
    "${LINEAGE_DIR}/out/host/linux-x86/bin/simg2img" "${PRODUCT_OUT}/${img}" "${ANDROID_OUT}/${img}" 2>/dev/null || \
        cp "${PRODUCT_OUT}/${img}" "${ANDROID_OUT}/${img}"
    sha256sum "${ANDROID_OUT}/${img}" > "${ANDROID_OUT}/${img}.sha256"
done

ls -lh "${ANDROID_OUT}"
echo "=== LineageOS 15.1 Build Complete ==="
