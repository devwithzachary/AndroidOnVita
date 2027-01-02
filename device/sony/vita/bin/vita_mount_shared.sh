#!/system/bin/sh
# Bind-mount ux0:android/shared/ to /data/media/0/VitaShared (/sdcard/VitaShared)

[ -d /vita_storage/android ] || exit 0

mkdir -p /vita_storage/android/shared
mkdir -p /data/media/0/VitaShared
chown 1023:1023 /data/media/0/VitaShared 2>/dev/null || true
chmod 0775 /data/media/0/VitaShared 2>/dev/null || true

if ! grep -q " /data/media/0/VitaShared " /proc/mounts 2>/dev/null; then
    mount -o bind /vita_storage/android/shared /data/media/0/VitaShared
fi

# Expose on-device extracted Venezia H.264 firmware to kernel request_firmware()
mkdir -p /dev/firmware
if [ -f /vita_storage/android/firmware/venezia/vipimg.bin ]; then
    ln -sfn /vita_storage/android/firmware/venezia /dev/firmware/venezia
elif [ -f /vita_storage/linux/firmware/venezia/vipimg.bin ]; then
    ln -sfn /vita_storage/linux/firmware/venezia /dev/firmware/venezia
fi
