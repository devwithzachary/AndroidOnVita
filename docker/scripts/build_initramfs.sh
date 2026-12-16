#!/usr/bin/env bash
set -euo pipefail

echo "=== Building AndroidOnVita Stage-1 BusyBox Initramfs ==="

BUILD_DIR="/build"
SRC_DIR="${BUILD_DIR}/sources"
OUTPUT_DIR="${BUILD_DIR}/output"
BUSYBOX_VER="1.36.1"
BUSYBOX_DIR="${SRC_DIR}/busybox-${BUSYBOX_VER}"
STAGE_DIR="${OUTPUT_DIR}/initramfs-stage"

mkdir -p "${SRC_DIR}" "${OUTPUT_DIR}"

if [ ! -d "${BUSYBOX_DIR}" ]; then
    echo "Downloading BusyBox ${BUSYBOX_VER}..."
    TARBALL="${SRC_DIR}/busybox-${BUSYBOX_VER}.tar.bz2"
    curl -fsSL "https://busybox.net/downloads/busybox-${BUSYBOX_VER}.tar.bz2" -o "${TARBALL}"
    tar -xjf "${TARBALL}" -C "${SRC_DIR}"
    rm -f "${TARBALL}"
fi

echo "Compiling static ARMv7 BusyBox..."
cd "${BUSYBOX_DIR}"
if [ ! -f "_install/bin/busybox" ]; then
    make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- defconfig
    sed -i 's/^# CONFIG_STATIC is not set/CONFIG_STATIC=y/' .config
    # CONFIG_TC fails against newer Linux 6.8+ kernel headers in Ubuntu 22.04
    sed -i 's/^CONFIG_TC=y/# CONFIG_TC is not set/' .config
    make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- oldconfig </dev/null >/dev/null
    make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- -j"$(nproc)"
    make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- install
fi

echo "Staging Stage-1 initramfs..."
rm -rf "${STAGE_DIR}"
mkdir -p "${STAGE_DIR}"/{bin,sbin,usr/bin,usr/sbin,proc,sys,dev,mnt/vita,newroot,run,tmp,lib/firmware/mrvl}
cp -a "${BUSYBOX_DIR}/_install/"* "${STAGE_DIR}/"
rm -f "${STAGE_DIR}/linuxrc"

cp "${BUILD_DIR}/initramfs/init" "${STAGE_DIR}/init"
chmod +x "${STAGE_DIR}/init"

# Stage Marvell 88W8787 firmware (prefer mounted /vita-linux, fallback to linux-firmware)
FW_DST="${STAGE_DIR}/lib/firmware/mrvl/sd8787_uapsta.bin"
if [ -f "/vita-linux/rootfs-overlay/lib/firmware/mrvl/sd8787_uapsta.bin" ]; then
    cp "/vita-linux/rootfs-overlay/lib/firmware/mrvl/sd8787_uapsta.bin" "${FW_DST}"
elif [ -f "${SRC_DIR}/sd8787_uapsta.bin" ]; then
    cp "${SRC_DIR}/sd8787_uapsta.bin" "${FW_DST}"
else
    echo "Downloading Marvell 88W8787 firmware..."
    curl -fsSL -o "${SRC_DIR}/sd8787_uapsta.bin" \
        https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/mrvl/sd8787_uapsta.bin
    cp "${SRC_DIR}/sd8787_uapsta.bin" "${FW_DST}"
fi

echo "Packing /build/output/rootfs.cpio.zst..."
cd "${STAGE_DIR}"
find . -print0 | cpio --null -H newc -o --quiet | zstd -19 -T0 --check -f -o "${OUTPUT_DIR}/rootfs.cpio.zst"

ls -lh "${OUTPUT_DIR}/rootfs.cpio.zst"
echo "=== Stage-1 Initramfs Build Complete ==="
