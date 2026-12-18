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
