#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
KERNEL_IMAGE="psvita-android-kernel"
ANDROID_IMAGE="psvita-android-aosp"
VITA_LINUX_DIR="${VITA_LINUX_DIR:-$(cd "${ROOT_DIR}/.." && pwd)/vita-linux}"

mkdir -p "${ROOT_DIR}/output" "${ROOT_DIR}/sources" "${ROOT_DIR}/ccache"
chmod +x "${ROOT_DIR}/docker/scripts/"*.sh 2>/dev/null || true

usage() {
    echo "Usage: $0 <command>"
    echo ""
    echo "Commands:"
    echo "  image-kernel   - Build Docker image for kernel, initramfs & VPK (${KERNEL_IMAGE})"
    echo "  image-android  - Build Docker image for LineageOS 15.1 (${ANDROID_IMAGE})"
    echo "  image          - Build both Docker images"
    echo "  initramfs      - Build Stage-1 BusyBox initramfs (output/rootfs.cpio.zst)"
    echo "  kernel         - Build Linux 6.12 Android kernel + DTBs (output/ux0/android/)"
    echo "  loaders        - Build VitaSDK baremetal loaders and AndroidOnVita.vpk"
    echo "  sync           - Sync LineageOS 15.1 source tree (sources/lineage/)"
    echo "  android        - Build LineageOS 15.1 system.img and vendor.img"
    echo "  microg         - Build optional microG addon archive (output/microg-addon.tar.gz)"
    echo "  starter-pack   - Build optional Starter Apps Pack archive (output/vita-starter-pack.tar.gz)"
    echo "  test-apps      - Download and verify 10-app test pack (output/test-apps/)"
    echo "  install-tests  - Install test app pack over ADB (optional IP [--reinstall])"
    echo "  bench          - Run automated ADB benchmarks and bug scan"
    echo "  bench-app      - Build standalone VitaBench reference APK (output/VitaBench.apk)"
    echo "  ref-bench      - Run automated VitaBench 2D/3D/Video/System suite over ADB"
    echo "  release <ver>  - Package VPK, OS images, and offline release zip (output/release/)"
    echo "  shell-kernel   - Open an interactive shell in ${KERNEL_IMAGE}"
    echo "  shell-android  - Open an interactive shell in ${ANDROID_IMAGE}"
    echo "  clean          - Clean output artifacts"
    exit 1
}

if [ $# -lt 1 ]; then
    usage
fi

build_kernel_image() {
    echo "=== Building Docker image: ${KERNEL_IMAGE} ==="
    docker build --platform linux/amd64 -t "${KERNEL_IMAGE}" -f "${ROOT_DIR}/docker/Dockerfile.kernel" "${ROOT_DIR}"
}

build_android_image() {
    echo "=== Building Docker image: ${ANDROID_IMAGE} ==="
    docker build --platform linux/amd64 -t "${ANDROID_IMAGE}" -f "${ROOT_DIR}/docker/Dockerfile.android" "${ROOT_DIR}"
}

ensure_image() {
    local img="$1"
    if ! docker image inspect "${img}" >/dev/null 2>&1; then
        if [ "${img}" = "${KERNEL_IMAGE}" ]; then
            build_kernel_image
        else
            build_android_image
        fi
    fi
}

run_in_kernel_docker() {
    ensure_image "${KERNEL_IMAGE}"
    local tty_flags="-i"
    if [ -t 0 ] && [ -t 1 ]; then
        tty_flags="-it"
    fi
    local extra_mounts=()
    if [ -d "${VITA_LINUX_DIR}" ]; then
        extra_mounts+=(-v "${VITA_LINUX_DIR}:/vita-linux:ro")
    fi
    docker run --rm --platform linux/amd64 ${tty_flags} \
        -v "${ROOT_DIR}:/build" \
        "${extra_mounts[@]}" \
        -w /build \
        "${KERNEL_IMAGE}" \
        "$@"
}

run_in_android_docker() {
    ensure_image "${ANDROID_IMAGE}"
    local tty_flags="-i"
    if [ -t 0 ] && [ -t 1 ]; then
        tty_flags="-it"
    fi
    local bind_device="${1:-yes}"
    shift
    mkdir -p "${ROOT_DIR}/.docker-home"
    if [ ! -f "${ROOT_DIR}/.docker-home/passwd" ]; then
        printf "root:x:0:0:root:/root:/bin/bash\nbuilder:x:%s:%s:builder:/build/.docker-home:/bin/bash\n" "$(id -u)" "$(id -g)" > "${ROOT_DIR}/.docker-home/passwd"
    fi
    local extra_mounts=(-v "${ROOT_DIR}/.docker-home/passwd:/etc/passwd:ro")
    if [ "${bind_device}" = "yes" ]; then
        mkdir -p "${ROOT_DIR}/sources/lineage/device/sony/vita"
        extra_mounts+=(-v "${ROOT_DIR}/device/sony/vita:/build/sources/lineage/device/sony/vita")
    fi
    docker run --rm --platform linux/amd64 ${tty_flags} \
        --shm-size=16g \
        --tmpfs /tmp:rw,exec,nosuid,size=8g \
        -u "$(id -u):$(id -g)" \
        -e HOME=/build/.docker-home \
        -e USER=builder \
        -v "${ROOT_DIR}:/build" \
        "${extra_mounts[@]}" \
        -w /build \
        "${ANDROID_IMAGE}" \
        "$@"
}

CMD="$1"
shift

case "${CMD}" in
    image-kernel)
        build_kernel_image
        ;;
    image-android)
        build_android_image
        ;;
    image)
        build_kernel_image
        build_android_image
        ;;
    initramfs)
        run_in_kernel_docker /build/docker/scripts/build_initramfs.sh
        ;;
    kernel)
        run_in_kernel_docker /build/docker/scripts/build_kernel.sh
        ;;
    loaders)
        run_in_kernel_docker /build/docker/scripts/build_loaders.sh
        ;;
    sync)
        run_in_android_docker no /build/docker/scripts/sync_lineage.sh
        ;;
    android)
        run_in_android_docker yes /build/docker/scripts/build_android.sh
        ;;
    microg)
        chmod +x "${ROOT_DIR}/scripts/build_microg_addon.sh"
        "${ROOT_DIR}/scripts/build_microg_addon.sh"
        ;;
    starter-pack)
        chmod +x "${ROOT_DIR}/scripts/build_starter_pack.sh"
        "${ROOT_DIR}/scripts/build_starter_pack.sh"
        ;;
    test-apps)
        chmod +x "${ROOT_DIR}/scripts/fetch_test_apps.py"
        python3 "${ROOT_DIR}/scripts/fetch_test_apps.py" "$@"
        ;;
    install-tests)
        chmod +x "${ROOT_DIR}/scripts/install_test_apps.sh"
        "${ROOT_DIR}/scripts/install_test_apps.sh" "$@"
        ;;
    bench)
        chmod +x "${ROOT_DIR}/scripts/run_android_benchmarks.py"
        python3 "${ROOT_DIR}/scripts/run_android_benchmarks.py" "$@"
        ;;
    bench-app)
        chmod +x "${ROOT_DIR}/scripts/generate_test_video.sh"
        "${ROOT_DIR}/scripts/generate_test_video.sh"
        run_in_android_docker yes /build/docker/scripts/build_vitabench.sh
        ;;
    ref-bench)
        chmod +x "${ROOT_DIR}/scripts/run_vita_bench.py"
        python3 "${ROOT_DIR}/scripts/run_vita_bench.py" "$@"
        ;;
    release)
        chmod +x "${ROOT_DIR}/scripts/package_release.sh"
        "${ROOT_DIR}/scripts/package_release.sh" "$@"
        ;;
    shell-kernel)
        if [ $# -eq 0 ]; then
            run_in_kernel_docker /bin/bash
        else
            run_in_kernel_docker /bin/bash "$@"
        fi
        ;;
    shell-android)
        if [ $# -eq 0 ]; then
            run_in_android_docker yes /bin/bash
        else
            run_in_android_docker yes /bin/bash "$@"
        fi
        ;;
    clean)
        echo "Cleaning output..."
        rm -rf "${ROOT_DIR}/output"
        mkdir -p "${ROOT_DIR}/output"
        echo "Done."
        ;;
    *)
        usage
        ;;
esac
