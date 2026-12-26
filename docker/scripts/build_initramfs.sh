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

E2FS_VER="1.47.0"
E2FS_SRC="${SRC_DIR}/e2fsprogs-${E2FS_VER}"
E2FS_BUILD="${SRC_DIR}/e2fsprogs-build"
if [ ! -d "${E2FS_SRC}" ]; then
    echo "Downloading e2fsprogs ${E2FS_VER}..."
    E2FS_TAR="${SRC_DIR}/e2fsprogs-${E2FS_VER}.tar.xz"
    curl -fsSL "https://mirrors.edge.kernel.org/pub/linux/kernel/people/tytso/e2fsprogs/v${E2FS_VER}/e2fsprogs-${E2FS_VER}.tar.xz" -o "${E2FS_TAR}" || \
        curl -fsSL "https://downloads.sourceforge.net/project/e2fsprogs/e2fsprogs/v${E2FS_VER}/e2fsprogs-${E2FS_VER}.tar.xz" -o "${E2FS_TAR}"
    tar -xJf "${E2FS_TAR}" -C "${SRC_DIR}"
    rm -f "${E2FS_TAR}"
fi
if [ ! -f "${E2FS_BUILD}/misc/mke2fs" ] || [ ! -f "${E2FS_BUILD}/e2fsck/e2fsck" ] || [ ! -f "${E2FS_BUILD}/resize/resize2fs" ]; then
    echo "Compiling static ARMv7 mke2fs, e2fsck, and resize2fs..."
    rm -rf "${E2FS_BUILD}"
    mkdir -p "${E2FS_BUILD}"
    cd "${E2FS_BUILD}"
    CC=arm-linux-gnueabihf-gcc LDFLAGS="-static" "${E2FS_SRC}/configure" \
        --host=arm-linux-gnueabihf \
        --disable-nls --disable-uuidd --disable-fsck --disable-defrag \
        --disable-fuse2fs --disable-elf-shlibs --disable-debugfs \
        --disable-imager --disable-testio-debug
    make -j"$(nproc)" libs
    make -j"$(nproc)" -C misc mke2fs mke2fs.conf
    make -j"$(nproc)" -C e2fsck e2fsck
    make -j"$(nproc)" -C resize resize2fs
fi

echo "Compiling static ARMv7 vita-android-splash..."
arm-linux-gnueabihf-gcc -O2 -static \
    -I"${BUILD_DIR}/app" -I"${BUILD_DIR}/design" \
    "${BUILD_DIR}/tools/vita-splash/vita-android-splash.c" \
    "${BUILD_DIR}/app/md3_fonts.c" \
    -lm -o "${E2FS_BUILD}/vita-android-splash"

echo "Staging Stage-1 initramfs..."
rm -rf "${STAGE_DIR}"
mkdir -p "${STAGE_DIR}"/{bin,sbin,etc,usr/bin,usr/sbin,proc,sys,dev,mnt/vita,newroot,run,tmp,lib/firmware/mrvl}
cp -a "${BUSYBOX_DIR}/_install/"* "${STAGE_DIR}/"
rm -f "${STAGE_DIR}/linuxrc"
arm-linux-gnueabihf-strip -o "${STAGE_DIR}/sbin/vita-android-splash" "${E2FS_BUILD}/vita-android-splash"
chmod 755 "${STAGE_DIR}/sbin/vita-android-splash"
arm-linux-gnueabihf-strip -o "${STAGE_DIR}/sbin/mke2fs" "${E2FS_BUILD}/misc/mke2fs"
arm-linux-gnueabihf-strip -o "${STAGE_DIR}/sbin/e2fsck" "${E2FS_BUILD}/e2fsck/e2fsck"
arm-linux-gnueabihf-strip -o "${STAGE_DIR}/sbin/resize2fs" "${E2FS_BUILD}/resize/resize2fs"
chmod 755 "${STAGE_DIR}/sbin/mke2fs" "${STAGE_DIR}/sbin/e2fsck" "${STAGE_DIR}/sbin/resize2fs"
cp "${E2FS_BUILD}/misc/mke2fs.conf" "${STAGE_DIR}/etc/mke2fs.conf"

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
