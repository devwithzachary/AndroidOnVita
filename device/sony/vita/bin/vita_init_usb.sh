#!/system/bin/sh
# Detect vita-udc under /sys/class/udc and enable Android ConfigFS USB gadget.
# On PSTV (or kernels without vita-udc), exits cleanly leaving Wi-Fi ADB active.

UDC=""
for entry in /sys/class/udc/*; do
    if [ -e "${entry}" ]; then
        UDC="$(basename "${entry}")"
        break
    fi
done

if [ -z "${UDC}" ]; then
    log -t vita_usb "No USB UDC controller present; keeping Wi-Fi ADB only"
    exit 0
fi

SERIAL="$(getprop ro.serialno)"
if [ -n "${SERIAL}" ] && [ -d /config/usb_gadget/g1/strings/0x409 ]; then
    echo "${SERIAL}" > /config/usb_gadget/g1/strings/0x409/serialnumber 2>/dev/null || true
fi

setprop sys.usb.controller "${UDC}"
setprop sys.usb.configfs 1

CFG="$(getprop persist.sys.usb.config)"
[ -n "${CFG}" ] || CFG="adb"
CUR_CFG="$(getprop sys.usb.config)"
if [ "${CUR_CFG}" != "${CFG}" ]; then
    setprop sys.usb.config "${CFG}"
fi
log -t vita_usb "Enabled USB ConfigFS gadget on controller ${UDC} (config=${CFG})"
