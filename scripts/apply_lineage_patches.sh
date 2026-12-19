#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LINEAGE_DIR="${ROOT_DIR}/sources/lineage"

if [ ! -d "${LINEAGE_DIR}" ]; then
    echo "ERROR: LineageOS source tree not found at ${LINEAGE_DIR}"
    exit 1
fi

apply_patch_dir() {
    local patch_dir="$1"
    local target_rel="$2"
    local target_dir="${LINEAGE_DIR}/${target_rel}"

    if [ ! -d "${patch_dir}" ]; then
        return 0
    fi
    if [ ! -d "${target_dir}" ]; then
        echo "ERROR: Target repo directory missing: ${target_dir}"
        exit 1
    fi

    for patch in "${patch_dir}/"*.patch; do
        [ -f "${patch}" ] || continue
        local name
        name="$(basename "${patch}")"
        if git -C "${target_dir}" apply --reverse --check "${patch}" >/dev/null 2>&1; then
            echo "[OK] ${target_rel}: ${name} (already applied)"
        else
            echo "[APPLY] ${target_rel}: ${name}"
            git -C "${target_dir}" apply "${patch}"
        fi
    done
}

apply_patch_dir "${ROOT_DIR}/patches/bionic" "bionic"
apply_patch_dir "${ROOT_DIR}/patches/frameworks_base" "frameworks/base"
apply_patch_dir "${ROOT_DIR}/patches/gralloc" "hardware/libhardware"
apply_patch_dir "${ROOT_DIR}/patches/system_connectivity_wificond" "system/connectivity/wificond"
apply_patch_dir "${ROOT_DIR}/patches/system_core" "system/core"

echo "=== All LineageOS patches verified/applied ==="
