#!/usr/bin/env bash
set -euo pipefail

echo "=== Building Linux 6.12 Kernel for AndroidOnVita ==="

BUILD_DIR="/build"
SRC_DIR="${BUILD_DIR}/sources"
OUTPUT_DIR="${BUILD_DIR}/output"
ANDROID_OUT="${OUTPUT_DIR}/ux0/android"
KERNEL_DIR="${SRC_DIR}/linux_vita"
CROSS_COMPILE="arm-linux-gnueabihf-"

mkdir -p "${SRC_DIR}" "${ANDROID_OUT}"

# Ensure Stage-1 initramfs exists
ROOTFS_ZST="${OUTPUT_DIR}/rootfs.cpio.zst"
if [ ! -f "${ROOTFS_ZST}" ]; then
    echo "rootfs.cpio.zst not found. Building Stage-1 initramfs first..."
    "${BUILD_DIR}/docker/scripts/build_initramfs.sh"
fi

# Resolve LinuxOnVita kernel source:
# Prefer already-patched local /vita-linux/sources/vita-linux-port/linux_vita when mounted,
# otherwise fall back to cloning LinuxOnVita (2.2.0) + linux_vita and applying patches.
LOCAL_VITA_KERNEL="/vita-linux/sources/vita-linux-port/linux_vita"
if [ -d "${LOCAL_VITA_KERNEL}" ]; then
    echo "Syncing pre-patched LinuxOnVita 2.2.0 kernel source from ${LOCAL_VITA_KERNEL}..."
    mkdir -p "${KERNEL_DIR}"
    rm -rf "${KERNEL_DIR}/.git"
    rsync -a --delete \
        --exclude='.git' \
        --exclude='.config*' \
        --exclude='rootfs.cpio*' \
        --exclude='*.o' \
        --exclude='*.ko' \
        --exclude='*.a' \
        --exclude='*.mod*' \
        --exclude='*.cmd' \
        --exclude='.*.cmd' \
        --exclude='*.dtb' \
        --exclude='zImage' \
        --exclude='Image' \
        --exclude='vmlinux*' \
        --exclude='System.map' \
        --exclude='Module.symvers' \
        --exclude='include/config/' \
        --exclude='include/generated/' \
        --exclude='arch/arm/include/generated/' \
        --exclude='scripts/kconfig/*conf' \
        --exclude='scripts/basic/fixdep' \
        "${LOCAL_VITA_KERNEL}/" "${KERNEL_DIR}/"

    if [ -f "/vita-linux/configs/kernel/vita_defconfig" ]; then
        cp "/vita-linux/configs/kernel/vita_defconfig" "${KERNEL_DIR}/arch/arm/configs/vita_defconfig"
    fi
else
    VITA_LINUX_SRC="/vita-linux"
    if [ ! -d "${VITA_LINUX_SRC}/patches/kernel" ]; then
        VITA_LINUX_SRC="${SRC_DIR}/LinuxOnVita"
        if [ ! -d "${VITA_LINUX_SRC}" ]; then
            echo "Cloning LinuxOnVita (branch 2.2.0) for kernel configs and drivers..."
            git clone --branch 2.2.0 --depth 1 https://github.com/devwithzachary/LinuxOnVita.git "${VITA_LINUX_SRC}"
        fi
    fi
    echo "Using standalone LinuxOnVita kernel assets from: ${VITA_LINUX_SRC}"

    if [ ! -d "${KERNEL_DIR}" ]; then
        echo "Cloning linux_vita (vita-port-6.12.0)..."
        git clone --branch vita-port-6.12.0 --depth 1 https://github.com/incognitojam/linux_vita.git "${KERNEL_DIR}"
    fi

    cd "${KERNEL_DIR}"
    if [ -f "${VITA_LINUX_SRC}/configs/kernel/vita_defconfig" ]; then
        cp "${VITA_LINUX_SRC}/configs/kernel/vita_defconfig" "${KERNEL_DIR}/arch/arm/configs/vita_defconfig"
    fi

    if [ -d "${VITA_LINUX_SRC}/patches/kernel" ]; then
        for p in "${VITA_LINUX_SRC}/patches/kernel/"*.patch; do
            if [ -f "$p" ]; then
                if git apply --check "$p" >/dev/null 2>&1; then
                    echo "Applying LinuxOnVita kernel patch: $(basename "$p")"
                    git apply "$p"
                elif git apply --reverse --check "$p" >/dev/null 2>&1; then
                    echo "Already applied: $(basename "$p")"
                elif git apply --recount "$p" >/dev/null 2>&1; then
                    echo "Applied with recount: $(basename "$p")"
                elif patch -p1 --fuzz=3 --forward --batch --dry-run < "$p" >/dev/null 2>&1; then
                    echo "Applied with patch --fuzz=3: $(basename "$p")"
                    patch -p1 --fuzz=3 --forward --batch < "$p"
                else
                    echo "WARN: Skipping patch that did not apply cleanly: $(basename "$p")"
                fi
            fi
        done
    fi
fi

cd "${KERNEL_DIR}"
cp "${ROOTFS_ZST}" "${KERNEL_DIR}/rootfs.cpio.zst"

echo "Configuring kernel (vita_defconfig + android.fragment)..."
make ARCH=arm CROSS_COMPILE="${CROSS_COMPILE}" vita_defconfig
./scripts/kconfig/merge_config.sh -m .config "${BUILD_DIR}/configs/kernel/android.fragment"
./scripts/config --file .config --set-str CONFIG_INITRAMFS_SOURCE "rootfs.cpio.zst"
./scripts/config --file .config --enable CONFIG_RD_ZSTD
make ARCH=arm CROSS_COMPILE="${CROSS_COMPILE}" olddefconfig

echo "Verifying LinuxOnVita 2.2.0 performance, memory & Venezia flags..."
grep -E "^(CONFIG_KERNEL_LZ4|CONFIG_PREEMPT|CONFIG_HIGH_RES_TIMERS|CONFIG_NO_HZ_IDLE|CONFIG_HZ_300|CONFIG_LRU_GEN|CONFIG_LRU_GEN_ENABLED|CONFIG_ZRAM_MULTI_COMP|CONFIG_SQUASHFS_DECOMP_MULTI_PERCPU|CONFIG_CPU_FREQ_GOV_SCHEDUTIL|CONFIG_TCP_CONG_BBR|CONFIG_UNWINDER_ARM)=" .config || true
grep -E "^(CONFIG_VIDEO_VITA_VENEZIA|CONFIG_CMA_SIZE_MBYTES|CONFIG_NETFILTER_XT_TARGET_TCPMSS)=" .config || true
grep -E "^# CONFIG_(MMC_DEBUG|DYNAMIC_DEBUG|SLUB_DEBUG|SCHED_DEBUG|DEBUG_PREEMPT) is not set" .config || true

echo "Setting Android bootargs in Vita DTS files..."
DTS_BASE="${KERNEL_DIR}/arch/arm/boot/dts"
if [ -d "${DTS_BASE}/sony" ] && [ -f "${DTS_BASE}/sony/vita1000.dts" ]; then
    DTS_BASE="${DTS_BASE}/sony"
fi

for dts in "${DTS_BASE}/vita1000.dts" "${DTS_BASE}/pstv.dts"; do
    if [ -f "${dts}" ]; then
        sed -i 's|bootargs = ".*";|bootargs = "androidboot.hardware=vita androidboot.selinux=permissive printk.devkmsg=on loglevel=3 vt.global_cursor_default=0 console=ttyS0,115200 console=tty0";|' "${dts}"
    fi
done
if [ -f "${DTS_BASE}/vita2000.dts" ]; then
    sed -i 's|bootargs = ".*";|bootargs = "androidboot.hardware=vita androidboot.selinux=permissive printk.devkmsg=on loglevel=3 vt.global_cursor_default=0 console=tty0";|' "${DTS_BASE}/vita2000.dts"
fi

echo "Compiling zImage and Device Tree blobs..."
make ARCH=arm CROSS_COMPILE="${CROSS_COMPILE}" -j"$(nproc)" zImage
make ARCH=arm CROSS_COMPILE="${CROSS_COMPILE}" scripts_dtc

DTS_REL="arch/arm/boot/dts"
if [ "${DTS_BASE}" = "${KERNEL_DIR}/arch/arm/boot/dts/sony" ]; then
    DTS_REL="arch/arm/boot/dts/sony"
fi

for model in vita1000 vita2000 pstv; do
    echo "  DTB     ${model}.dtb"
    "${CROSS_COMPILE}cpp" -nostdinc -I include -I arch/arm/boot/dts -I "${DTS_REL}" -I include/dt-bindings \
        -undef -x assembler-with-cpp "${DTS_REL}/${model}.dts" | \
    scripts/dtc/dtc -I dts -O dtb -o "${DTS_REL}/${model}.dtb" -
done

cp "${KERNEL_DIR}/arch/arm/boot/zImage" "${ANDROID_OUT}/zImage"
cp "${DTS_BASE}/vita1000.dtb" "${ANDROID_OUT}/vita1000.dtb"
cp "${DTS_BASE}/vita2000.dtb" "${ANDROID_OUT}/vita2000.dtb"
cp "${DTS_BASE}/pstv.dtb" "${ANDROID_OUT}/pstv.dtb"
cp "${DTS_BASE}/vita1000.dtb" "${ANDROID_OUT}/vita.dtb"

ls -lh "${ANDROID_OUT}/zImage" "${ANDROID_OUT}"/*.dtb
echo "=== Linux 6.12 Android Kernel Build Complete ==="
