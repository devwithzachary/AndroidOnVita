/* SPDX-License-Identifier: MIT */
/*
 * Power HAL for PlayStation Vita (CPUFreq governor management)
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>

#include <hardware/hardware.h>
#include <hardware/power.h>
#include <log/log.h>

#define VITA_CPUFREQ_GOV_PATH \
    "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"
#define VITA_TS_SLEEP_PATH \
    "/sys/bus/platform/devices/vita-syscon-ts/sleep_mode"
#define VITA_BTN_SLEEP_PATH \
    "/sys/bus/platform/devices/vita-syscon-buttons/sleep_mode"

static pthread_mutex_t g_power_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_interactive = 1;

static void write_sysfs_str(const char *path, const char *val) {
    int fd = open(path, O_WRONLY);
    if (fd >= 0) {
        ssize_t n = write(fd, val, strlen(val));
        (void)n;
        close(fd);
    }
}

static void write_governor(const char *gov) {
    write_sysfs_str(VITA_CPUFREQ_GOV_PATH, gov);
}

static void vita_power_init(struct power_module *module) {
    (void)module;
    pthread_mutex_lock(&g_power_lock);
    g_interactive = 1;
    write_governor("performance");
    write_sysfs_str(VITA_TS_SLEEP_PATH, "0");
    write_sysfs_str(VITA_BTN_SLEEP_PATH, "0");
    pthread_mutex_unlock(&g_power_lock);
    ALOGI("Initialized power.vita CPUFreq HAL");
}

static void vita_set_interactive(struct power_module *module, int on) {
    (void)module;
    pthread_mutex_lock(&g_power_lock);
    g_interactive = (on != 0) ? 1 : 0;
    write_governor(g_interactive ? "performance" : "powersave");
    write_sysfs_str(VITA_TS_SLEEP_PATH, g_interactive ? "0" : "1");
    write_sysfs_str(VITA_BTN_SLEEP_PATH, g_interactive ? "0" : "1");
    pthread_mutex_unlock(&g_power_lock);
}

static void vita_power_hint(struct power_module *module, power_hint_t hint,
                            void *data) {
    (void)module;
    (void)data;
    switch (hint) {
    case POWER_HINT_INTERACTION:
    case POWER_HINT_LAUNCH:
    case POWER_HINT_CPU_BOOST:
        pthread_mutex_lock(&g_power_lock);
        if (g_interactive)
            write_governor("performance");
        pthread_mutex_unlock(&g_power_lock);
        break;
    default:
        break;
    }
}

static void vita_set_feature(struct power_module *module, feature_t feature,
                             int state) {
    (void)module;
    (void)feature;
    (void)state;
}

static struct hw_module_methods_t vita_power_module_methods = {
    .open = NULL,
};

struct power_module HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = POWER_MODULE_API_VERSION_0_2,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = POWER_HARDWARE_MODULE_ID,
        .name = "PlayStation Vita Power HAL",
        .author = "AndroidOnVita",
        .methods = &vita_power_module_methods,
    },
    .init = vita_power_init,
    .setInteractive = vita_set_interactive,
    .powerHint = vita_power_hint,
    .setFeature = vita_set_feature,
};
