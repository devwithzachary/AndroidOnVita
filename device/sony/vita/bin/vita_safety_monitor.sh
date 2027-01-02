#!/system/bin/sh
# Thermal throttling and critical-battery safeguard daemon for PlayStation Vita.
# Reads Syscon battery/PMIC temperatures and battery capacity every 15 seconds.
# Safely skips battery checks on PSTV (no vita-battery sysfs node).

POLL_SEC=15

# Thermal thresholds in millidegrees Celsius
THERM_WARN_MC=50000
THERM_WARN_CLEAR_MC=45000
THERM_SEVERE_MC=58000
THERM_SEVERE_CLEAR_MC=52000
THERM_CRIT_MC=68000

# Critical battery threshold (<= 2%, i.e. below 3%)
BATT_CRIT_PCT=2

CPU_MAX_PATH="/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq"
CPU_BOOST_PATH="/sys/devices/system/cpu/cpufreq/boost"
BATT_CAP_PATH="/sys/class/power_supply/vita-battery/capacity"
BATT_STAT_PATH="/sys/class/power_supply/vita-battery/status"
BATT_TEMP_PATH="/sys/class/power_supply/vita-battery/temp"

thermal_state="normal"
crit_therm_hits=0
crit_batt_hits=0

read_max_temp_mc() {
    max_mc=0

    if [ -r "${BATT_TEMP_PATH}" ]; then
        raw_dc="$(cat "${BATT_TEMP_PATH}" 2>/dev/null || echo 0)"
        case "${raw_dc}" in
            ''|*[!0-9-]*) ;;
            *)
                mc=$((raw_dc * 100))
                if [ "${mc}" -gt 0 ] && [ "${mc}" -lt 120000 ] && [ "${mc}" -gt "${max_mc}" ]; then
                    max_mc="${mc}"
                fi
                ;;
        esac
    fi

    for tfile in /sys/class/hwmon/hwmon*/temp*_input; do
        [ -r "${tfile}" ] || continue
        mc="$(cat "${tfile}" 2>/dev/null || echo 0)"
        case "${mc}" in
            ''|*[!0-9-]*) ;;
            *)
                if [ "${mc}" -gt 0 ] && [ "${mc}" -lt 120000 ] && [ "${mc}" -gt "${max_mc}" ]; then
                    max_mc="${mc}"
                fi
                ;;
        esac
    done

    echo "${max_mc}"
}

apply_normal_freq() {
    boost="$(getprop persist.vita.cpu_boost)"
    if [ "${boost}" = "1" ]; then
        echo 1 > "${CPU_BOOST_PATH}" 2>/dev/null || true
        echo 500000 > "${CPU_MAX_PATH}" 2>/dev/null || true
    else
        echo 444000 > "${CPU_MAX_PATH}" 2>/dev/null || true
        echo 0 > "${CPU_BOOST_PATH}" 2>/dev/null || true
    fi
}

safe_shutdown() {
    reason="$1"
    log -p e -t vita_safety "Initiating clean shutdown (reason=${reason})"
    stop vita_logcat >/dev/null 2>&1 || setprop ctl.stop vita_logcat
    sync
    sync
    setprop sys.powerctl "shutdown,${reason}"
    exit 0
}

setprop vendor.vita.thermal_state "normal"
log -t vita_safety "Safety monitor started (poll=${POLL_SEC}s)"

while true; do
    temp_mc="$(read_max_temp_mc)"
    new_state="${thermal_state}"

    if [ "${temp_mc}" -ge "${THERM_CRIT_MC}" ]; then
        crit_therm_hits=$((crit_therm_hits + 1))
        new_state="severe"
        log -p w -t vita_safety "Critical temperature detected (${temp_mc} mC, hit ${crit_therm_hits}/2)"
        if [ "${crit_therm_hits}" -ge 2 ]; then
            safe_shutdown "thermal"
        fi
    else
        crit_therm_hits=0
        if [ "${temp_mc}" -ge "${THERM_SEVERE_MC}" ]; then
            new_state="severe"
        elif [ "${thermal_state}" = "severe" ] && [ "${temp_mc}" -lt "${THERM_SEVERE_CLEAR_MC}" ]; then
            if [ "${temp_mc}" -ge "${THERM_WARN_MC}" ]; then
                new_state="warm"
            else
                new_state="normal"
            fi
        elif [ "${thermal_state}" = "normal" ] && [ "${temp_mc}" -ge "${THERM_WARN_MC}" ]; then
            new_state="warm"
        elif [ "${thermal_state}" = "warm" ] && [ "${temp_mc}" -lt "${THERM_WARN_CLEAR_MC}" ]; then
            new_state="normal"
        fi
    fi

    if [ "${new_state}" != "${thermal_state}" ]; then
        thermal_state="${new_state}"
        setprop vendor.vita.thermal_state "${thermal_state}"
        log -t vita_safety "Thermal state -> ${thermal_state} (${temp_mc} mC)"
        if [ "${thermal_state}" = "severe" ]; then
            echo 333000 > "${CPU_MAX_PATH}" 2>/dev/null || true
            echo 0 > "${CPU_BOOST_PATH}" 2>/dev/null || true
        elif [ "${thermal_state}" = "warm" ]; then
            echo 444000 > "${CPU_MAX_PATH}" 2>/dev/null || true
            echo 0 > "${CPU_BOOST_PATH}" 2>/dev/null || true
        else
            apply_normal_freq
        fi
    fi

    if [ -r "${BATT_CAP_PATH}" ]; then
        cap="$(cat "${BATT_CAP_PATH}" 2>/dev/null || echo "")"
        stat="$(cat "${BATT_STAT_PATH}" 2>/dev/null || echo "")"
        case "${cap}" in
            ''|*[!0-9]*)
                crit_batt_hits=0
                ;;
            *)
                if [ "${cap}" -le "${BATT_CRIT_PCT}" ] && [ "${stat}" != "Charging" ] && [ "${stat}" != "Full" ]; then
                    crit_batt_hits=$((crit_batt_hits + 1))
                    log -p w -t vita_safety "Critical battery ${cap}% (${stat}, hit ${crit_batt_hits}/2)"
                    if [ "${crit_batt_hits}" -ge 2 ]; then
                        safe_shutdown "battery"
                    fi
                else
                    crit_batt_hits=0
                fi
                ;;
        esac
    fi

    sleep "${POLL_SEC}"
done
