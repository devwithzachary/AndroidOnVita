#!/system/bin/sh
# One-time and boot-time Android 8.1 Go UI tuning for PS Vita

settings put global window_animation_scale 0
settings put global transition_animation_scale 0
settings put global animator_duration_scale 0

if [ ! -f /data/vendor/vita_tuned_v1 ]; then
    locksettings set-disabled true
    wm dismiss-keyguard
    settings put system screen_off_timeout 300000
    touch /data/vendor/vita_tuned_v1
fi

if [ ! -f /data/vendor/vita_tuned_v2 ]; then
    for pkg in \
        org.lineageos.updater \
        org.lineageos.audiofx \
        com.android.email \
        com.android.exchange \
        com.android.printspooler \
        com.android.bips \
        com.android.dreams.basic \
        com.android.dreams.phototable \
        com.android.wallpaper.livepicker \
        com.stevesoltys.seedvault \
        com.android.traceur \
        com.android.se \
        com.android.smspush
    do
        pm disable-user --user 0 "$pkg" >/dev/null 2>&1 || true
    done
    touch /data/vendor/vita_tuned_v2
fi

if [ ! -f /data/vendor/vita_tuned_v3 ]; then
    content insert --uri content://lineagesettings/system --bind name:s:volume_keys_control_ring_stream --bind value:s:0 >/dev/null 2>&1 || true
    settings put system volume_keys_control_ring_stream 0 >/dev/null 2>&1 || true
    touch /data/vendor/vita_tuned_v3
fi

if [ ! -f /data/vendor/vita_tuned_v4 ]; then
    for pkg in \
        com.android.cellbroadcastreceiver \
        com.android.calllogbackup \
        com.android.managedprovisioning \
        com.android.wallpaperbackup \
        com.android.sharedstoragebackup \
        com.android.statementservice \
        com.android.cts.priv.ctsshim \
        com.android.cts.ctsshim
    do
        pm disable-user --user 0 "$pkg" >/dev/null 2>&1 || true
    done
    touch /data/vendor/vita_tuned_v4
fi

if [ ! -f /data/vendor/vita_tuned_v5 ]; then
    for pkg in \
        com.android.providers.blockednumber \
        com.android.providers.userdictionary \
        com.android.printservice.recommendation \
        org.lineageos.weather.provider \
        com.cyanogenmod.lockclock \
        com.android.camera2 \
        com.android.contacts \
        com.android.calendar \
        com.android.mms.service
    do
        pm disable-user --user 0 "$pkg" >/dev/null 2>&1 || true
    done
    touch /data/vendor/vita_tuned_v5
fi

if [ -f /vita_storage/android/microg-addon.tar.gz ] && [ ! -f /data/vendor/vita_microg_installed ]; then
    mkdir -p /data/local/tmp/microg
    if tar -xzf /vita_storage/android/microg-addon.tar.gz -C /data/local/tmp/microg; then
        for apk in /data/local/tmp/microg/*.apk; do
            [ -f "$apk" ] && pm install -r "$apk" >/dev/null 2>&1 || true
        done
        pm grant com.google.android.gms android.permission.FAKE_PACKAGE_SIGNATURE >/dev/null 2>&1 || true
        pm grant com.android.vending android.permission.FAKE_PACKAGE_SIGNATURE >/dev/null 2>&1 || true
        touch /data/vendor/vita_microg_installed
    fi
    rm -rf /data/local/tmp/microg
fi

if [ -f /vita_storage/android/vita-starter-pack.tar.gz ] && [ ! -f /data/vendor/vita_starter_pack_installed ]; then
    mkdir -p /data/local/tmp/starter_pack
    if tar -xzf /vita_storage/android/vita-starter-pack.tar.gz -C /data/local/tmp/starter_pack; then
        for apk in /data/local/tmp/starter_pack/*.apk; do
            [ -f "$apk" ] && pm install -r "$apk" >/dev/null 2>&1 || true
        done
        touch /data/vendor/vita_starter_pack_installed
    fi
    rm -rf /data/local/tmp/starter_pack
fi

/system/bin/sh /vendor/bin/vita_mount_shared.sh >/dev/null 2>&1 || true
am broadcast -a android.intent.action.MEDIA_SCANNER_SCAN_FILE -d file:///sdcard/VitaShared >/dev/null 2>&1 || true
