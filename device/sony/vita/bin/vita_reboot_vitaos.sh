#!/system/bin/sh
# Flush ext4 loopback images and SD2Vita storage before rebooting to VitaOS

log -t vita_reboot "Clean Reboot to VitaOS requested"
setprop vendor.vita.reboot_vitaos 0
stop vita_logcat >/dev/null 2>&1 || setprop ctl.stop vita_logcat
sync
sync
setprop sys.powerctl reboot,vitaos
