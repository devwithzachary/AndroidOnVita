#!/system/bin/sh
# Bundle diagnostics into ux0:android/logs/vita-diag-<timestamp>.tar.gz

LOG_DIR="/vita_storage/android/logs"
STAGE="/data/local/tmp/vita_diag_stage"

mkdir -p "${LOG_DIR}"
rm -rf "${STAGE}"
mkdir -p "${STAGE}"

TS="$(date +%Y%m%d-%H%M%S 2>/dev/null || echo boot)"
ARCHIVE_NAME="vita-diag-${TS}.tar.gz"
ARCHIVE_PATH="${LOG_DIR}/${ARCHIVE_NAME}"

{
    echo "=== AndroidOnVita Diagnostics Summary ==="
    echo "Timestamp: $(date 2>/dev/null || echo unknown)"
    echo "Kernel: $(uname -a)"
    echo "Model: $(cat /proc/device-tree/model 2>/dev/null || echo unknown)"
    echo "Uptime: $(uptime 2>/dev/null || echo unknown)"
    echo "Build: $(getprop ro.build.display.id)"
    echo "CPU Boost: $(getprop persist.vita.cpu_boost)"
    echo "CPU Governor: $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null || echo unknown)"
    echo "CPU Max Freq: $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq 2>/dev/null || echo unknown)"
    echo "Battery Capacity: $(cat /sys/class/power_supply/vita-battery/capacity 2>/dev/null || echo n/a)"
    echo "Battery Status: $(cat /sys/class/power_supply/vita-battery/status 2>/dev/null || echo n/a)"
    echo "Battery Voltage: $(cat /sys/class/power_supply/vita-battery/voltage_now 2>/dev/null || echo n/a)"
    echo ""
    echo "--- Memory ---"
    free -m 2>/dev/null || true
    echo ""
    echo "--- Disk Usage ---"
    df -h 2>/dev/null || true
    echo ""
    echo "--- Network (mlan0) ---"
    ip addr show mlan0 2>/dev/null || true
} > "${STAGE}/summary.txt" 2>&1

dmesg > "${STAGE}/dmesg.log" 2>&1 || true
logcat -d -v threadtime > "${STAGE}/logcat.log" 2>&1 || true
dumpsys meminfo --short > "${STAGE}/meminfo.txt" 2>&1 || true
dumpsys media.audio_flinger > "${STAGE}/audio_flinger.txt" 2>&1 || true

if [ -f "${LOG_DIR}/boot_diag.log" ]; then
    cp "${LOG_DIR}/boot_diag.log" "${STAGE}/boot_diag.log" 2>/dev/null || true
fi

tar -C "${STAGE}" -czf "${ARCHIVE_PATH}" . 2>/dev/null || true
cp "${STAGE}/summary.txt" "${LOG_DIR}/latest_diag_summary.txt" 2>/dev/null || true
sync
rm -rf "${STAGE}"

setprop vendor.vita.export_diag.last "${ARCHIVE_NAME}"
setprop vendor.vita.export_diag 0
log -t vita_diag "Exported diagnostics to ${ARCHIVE_PATH}"
