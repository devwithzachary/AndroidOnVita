#!/usr/bin/env bash
set -euo pipefail

echo "=== Building PS Vita Baremetal Loaders and AndroidOnVita.vpk ==="

BUILD_DIR="/build"
SRC_DIR="${BUILD_DIR}/sources"
OUTPUT_DIR="${BUILD_DIR}/output"
ANDROID_OUT="${OUTPUT_DIR}/ux0/android"
VPK_OUT="${OUTPUT_DIR}/vpk"

mkdir -p "${SRC_DIR}" "${ANDROID_OUT}" "${VPK_OUT}"

export VITASDK=/usr/local/vitasdk
export PATH="${VITASDK}/bin:${PATH}"
git config --global --add safe.directory '*' 2>/dev/null || true

cd "${SRC_DIR}"

# Ensure taihen and curl headers/libraries are installed
if [ ! -f "${VITASDK}/arm-vita-eabi/include/taihen.h" ]; then
    echo "Installing taihen via vdpm..."
    echo "y" | vdpm taihen
fi
if [ ! -f "${VITASDK}/arm-vita-eabi/include/curl/curl.h" ]; then
    echo "Installing curl via vdpm..."
    echo "y" | vdpm curl
fi

# 1. Build vita-baremetal-loader (Kernel plugin)
echo "[1/4] Building vita-baremetal-loader..."
if [ ! -d "vita-baremetal-loader" ]; then
    git clone https://github.com/xerpi/vita-baremetal-loader.git
fi
cd vita-baremetal-loader
git checkout -f 591bde6
git clean -fd || true
for patch in "${BUILD_DIR}/patches/vita-baremetal-loader/"*.patch; do
    if [ -f "$patch" ]; then
        git apply "$patch"
    fi
done
make clean || true
make CFLAGS="-std=gnu17 -Wl,-q -Wall -O0 -nostartfiles -mcpu=cortex-a9 -mthumb-interwork"
if [ -f "baremetal-loader_363.skprx" ]; then
    cp baremetal-loader_363.skprx "${ANDROID_OUT}/baremetal-loader.skprx"
    cp baremetal-loader.skprx "${ANDROID_OUT}/baremetal-loader_360.skprx" 2>/dev/null || true
elif [ -f "baremetal-loader.skprx" ]; then
    cp baremetal-loader.skprx "${ANDROID_OUT}/baremetal-loader.skprx"
fi
cd "${SRC_DIR}"

# 2. Build and install libbaremetal
echo "[2/4] Building and installing libbaremetal..."
if [ ! -d "vita-libbaremetal" ]; then
    git clone https://github.com/xerpi/vita-libbaremetal.git
fi
cd vita-libbaremetal
git checkout -f 656a537
git clean -fd || true
for patch in "${BUILD_DIR}/patches/vita-libbaremetal/"*.patch; do
    if [ -f "$patch" ]; then
        git apply "$patch"
    fi
done
cd libbaremetal
make clean || true
make install
cd "${SRC_DIR}"

# 3. Build vita-baremetal-linux-loader (Payload)
echo "[3/4] Building vita-baremetal-linux-loader..."
if [ ! -d "vita-baremetal-linux-loader" ]; then
    git clone https://github.com/xerpi/vita-baremetal-linux-loader.git
fi
cd vita-baremetal-linux-loader
git checkout -f d0ba629
git clean -fd || true
for patch in "${BUILD_DIR}/patches/vita-baremetal-linux-loader/"*.patch; do
    if [ -f "$patch" ]; then
        git apply "$patch"
    fi
done
make clean || true
make CFLAGS="-std=gnu17 -Iinclude -IFatFs -mcpu=cortex-a9 -mthumb-interwork -O0 -g3 -Wall -Wno-unused-const-variable -ffreestanding"
cp vita-baremetal-linux-loader.bin "${ANDROID_OUT}/payload.bin"
cd "${SRC_DIR}"

# Ensure clean wpa_supplicant.conf template is in ANDROID_OUT for bundling into VPK
cat << 'EOF' > "${ANDROID_OUT}/wpa_supplicant.conf"
# AndroidOnVita Wi-Fi Configuration
# ==================================
# Edit this file with your Wi-Fi credentials if needed.

ctrl_interface=/var/run/wpa_supplicant
update_config=1

network={
    ssid="YourWiFiNetworkName"
    psk="YourWiFiPassword"
    key_mgmt=WPA-PSK
}
EOF

# Ensure kernel is built if zImage is missing
if [ ! -f "${ANDROID_OUT}/zImage" ]; then
    echo "Notice: ${ANDROID_OUT}/zImage not found. Building kernel first..."
    "${BUILD_DIR}/docker/scripts/build_kernel.sh"
fi

# 3.5 Build on-device Venezia firmware extractor kernel plugin (bundled in VPK only)
echo "[3.5/4] Building on-device Venezia firmware extractor plugin..."
cd "${BUILD_DIR}/app/fw_extractor"
make clean || true
make
cd "${SRC_DIR}"

# 4. Build AndroidOnVita (All-in-one Bootstrapper & Installer VPK)
echo "[4/4] Building AndroidOnVita VPK..."
APP_DIR_SRC="${BUILD_DIR}/app"
cd "${APP_DIR_SRC}"
rm -rf build && mkdir -p build && cd build
cmake -DANDROID_FILES_DIR="${ANDROID_OUT}" ..
make
cp *.vpk "${VPK_OUT}/AndroidOnVita.vpk"
cp *.vpk "${OUTPUT_DIR}/AndroidOnVita.vpk"

# Pre-extract VPK for direct folder deployment (ux0:app/ANDONVITA)
APP_DIR="${OUTPUT_DIR}/ux0/app/ANDONVITA"
rm -rf "${APP_DIR}"
mkdir -p "${APP_DIR}"
unzip -qo "${VPK_OUT}/AndroidOnVita.vpk" -d "${APP_DIR}"

cd "${SRC_DIR}"

echo "All loaders and AndroidOnVita.vpk built successfully!"
ls -lh "${ANDROID_OUT}/baremetal-loader.skprx" "${ANDROID_OUT}/payload.bin" "${OUTPUT_DIR}/AndroidOnVita.vpk"
