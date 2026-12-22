#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PACK_DIR="${ROOT_DIR}/output/test-apps"
MANIFEST="${PACK_DIR}/manifest.json"
REINSTALL=0
TARGET=""

for arg in "$@"; do
    case "${arg}" in
        --reinstall)
            REINSTALL=1
            ;;
        -h|--help)
            echo "Usage: $0 [vita-ip[:5555]] [--reinstall]"
            exit 0
            ;;
        *)
            TARGET="${arg}"
            ;;
    esac
done

HOST_ADB="${ROOT_DIR}/sources/lineage/out/host/linux-x86/bin/adb"
if [ -x "${HOST_ADB}" ]; then
    ADB="${HOST_ADB}"
elif command -v adb >/dev/null 2>&1; then
    ADB="$(command -v adb)"
else
    echo "ERROR: adb not found (checked ${HOST_ADB} and PATH)." >&2
    exit 1
fi

if [ ! -f "${MANIFEST}" ]; then
    echo "ERROR: Manifest not found at ${MANIFEST}. Run './build.sh test-apps' first." >&2
    exit 1
fi

if [ -n "${TARGET}" ]; then
    if [[ "${TARGET}" != *:* ]]; then
        TARGET="${TARGET}:5555"
    fi
    echo "Connecting to ${TARGET}..."
    "${ADB}" connect "${TARGET}"
    SERIAL="${TARGET}"
else
    DEVICES="$("${ADB}" devices | awk 'NR>1 && $2=="device" {print $1}')"
    COUNT="$(printf '%s\n' "${DEVICES}" | sed '/^$/d' | wc -l)"
    if [ "${COUNT}" -eq 0 ]; then
        echo "ERROR: No ADB device connected. Pass the Vita IP (e.g. $0 192.168.0.123)." >&2
        exit 1
    elif [ "${COUNT}" -gt 1 ]; then
        echo "ERROR: Multiple ADB devices connected. Specify one IP/serial." >&2
        "${ADB}" devices
        exit 1
    fi
    SERIAL="$(printf '%s\n' "${DEVICES}" | head -n 1)"
fi

echo "Waiting for device ${SERIAL}..."
"${ADB}" -s "${SERIAL}" wait-for-device

ABI="$("${ADB}" -s "${SERIAL}" shell getprop ro.product.cpu.abi | tr -d '\r')"
SDK="$("${ADB}" -s "${SERIAL}" shell getprop ro.build.version.sdk | tr -d '\r')"
MODEL="$("${ADB}" -s "${SERIAL}" shell getprop ro.product.model | tr -d '\r')"
echo "Connected: model=${MODEL}, abi=${ABI}, sdk=${SDK}"
"${ADB}" -s "${SERIAL}" shell df -h /data 2>/dev/null || true

# Keep screen awake so the 5-minute sleep timeout does not drop Wi-Fi ADB mid-install
"${ADB}" -s "${SERIAL}" shell "svc power stayon true; input keyevent KEYCODE_WAKEUP" >/dev/null 2>&1 || true
trap '"${ADB}" -s "${SERIAL}" shell "svc power stayon false" >/dev/null 2>&1 || true' EXIT

if [[ "${ABI}" != "armeabi-v7a" ]]; then
    echo "WARNING: Expected armeabi-v7a device, got ${ABI}." >&2
fi
if [ -n "${SDK}" ] && [ "${SDK}" -lt 27 ] 2>/dev/null; then
    echo "WARNING: Device SDK ${SDK} is older than API 27 (Android 8.1)." >&2
fi

INSTALLED_LIST="$("${ADB}" -s "${SERIAL}" shell pm list packages | tr -d '\r' | sed 's/^package://')"

INSTALLED_COUNT=0
SKIPPED_COUNT=0
FAILED_COUNT=0
FAILED_NAMES=""

while IFS=$'\t' read -r NAME PKG FILE; do
    APK_PATH="${PACK_DIR}/${FILE}"
    if [ ! -f "${APK_PATH}" ]; then
        echo "[FAIL] ${NAME}: missing file ${APK_PATH}"
        FAILED_COUNT=$((FAILED_COUNT + 1))
        FAILED_NAMES="${FAILED_NAMES} ${NAME}"
        continue
    fi

    if [ "${REINSTALL}" -eq 0 ] && printf '%s\n' "${INSTALLED_LIST}" | grep -Fxq "${PKG}"; then
        echo "[SKIP] ${NAME} (${PKG}) already installed"
        SKIPPED_COUNT=$((SKIPPED_COUNT + 1))
        continue
    fi

    if ! "${ADB}" -s "${SERIAL}" get-state >/dev/null 2>&1; then
        "${ADB}" connect "${SERIAL}" >/dev/null 2>&1 || true
        "${ADB}" -s "${SERIAL}" wait-for-device || true
    fi
    "${ADB}" -s "${SERIAL}" shell "input keyevent KEYCODE_WAKEUP" >/dev/null 2>&1 || true

    echo "[INSTALL] ${NAME} (${PKG}) from ${FILE}..."
    if "${ADB}" -s "${SERIAL}" install -r -g "${APK_PATH}"; then
        echo "[OK] ${NAME}"
        INSTALLED_COUNT=$((INSTALLED_COUNT + 1))
    else
        echo "[FAIL] ${NAME} (${PKG})"
        FAILED_COUNT=$((FAILED_COUNT + 1))
        FAILED_NAMES="${FAILED_NAMES} ${NAME}"
    fi
done < <(python3 -c '
import json, sys
data = json.load(open(sys.argv[1], encoding="utf-8"))
for app in data.get("apps", []):
    print("\t".join((app["name"], app["package"], app["apk_file"])))
' "${MANIFEST}")

echo ""
echo "=== Install Summary ==="
echo "  Installed: ${INSTALLED_COUNT}"
echo "  Skipped:   ${SKIPPED_COUNT}"
echo "  Failed:    ${FAILED_COUNT}"
if [ "${FAILED_COUNT}" -gt 0 ]; then
    echo "  Failed apps:${FAILED_NAMES}"
    exit 1
fi
