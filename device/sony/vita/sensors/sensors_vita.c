/* SPDX-License-Identifier: MIT */
/*
 * Motion & compass sensors HAL for PlayStation Vita backed by LinuxOnVita's
 * vita-motion IIO driver (/sys/bus/iio/devices/iio:device*).
 *
 * Exposes:
 *   - Accelerometer (m/s^2)
 *   - Gyroscope (rad/s)
 *   - Magnetometer / Compass (microTesla, converted from IIO Gauss)
 */

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <hardware/hardware.h>
#include <hardware/sensors.h>
#include <log/log.h>

#define VITA_SENSOR_COUNT       3
#define VITA_IDX_ACCEL          0
#define VITA_IDX_GYRO           1
#define VITA_IDX_MAGN           2

#define VITA_HANDLE_ACCEL       1
#define VITA_HANDLE_GYRO        2
#define VITA_HANDLE_MAGN        3

#define VITA_MIN_PERIOD_NS      10000000LL   /* 10 ms (100 Hz) */
#define VITA_MIN_MAGN_PERIOD_NS 20000000LL   /* 20 ms (50 Hz) */
#define VITA_MAX_PERIOD_NS      200000000LL  /* 200 ms (5 Hz) */
#define VITA_DEFAULT_PERIOD_NS  50000000LL   /* 50 ms (20 Hz) */

#define VITA_ACCEL_SCALE_DEF    0.001197101f /* m/s^2 per LSB (+/-4g) */
#define VITA_GYRO_SCALE_DEF     0.001065264f /* rad/s per LSB (+/-2000 dps) */
#define VITA_MAGN_SCALE_DEF_G   0.000375f    /* Gauss per LSB (AK8975C) */

struct vita_sensors_ctx {
    struct sensors_poll_device_1 dev;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    int closing;

    char iio_dir[64];
    int has_iio;
    int has_magn;

    float accel_scale;
    float gyro_scale;
    float magn_scale_ut;

    int enabled[VITA_SENSOR_COUNT];
    int64_t period_ns[VITA_SENSOR_COUNT];
    int64_t next_sample_ns[VITA_SENSOR_COUNT];
    int flush_pending[VITA_SENSOR_COUNT];
};

static const struct sensor_t g_sensor_defs[VITA_SENSOR_COUNT] = {
    {
        .name = "PlayStation Vita Accelerometer",
        .vendor = "Sony / LinuxOnVita",
        .version = 1,
        .handle = VITA_HANDLE_ACCEL,
        .type = SENSOR_TYPE_ACCELEROMETER,
        .maxRange = 39.2266f,
        .resolution = VITA_ACCEL_SCALE_DEF,
        .power = 0.5f,
        .minDelay = 10000,
        .fifoReservedEventCount = 0,
        .fifoMaxEventCount = 0,
        .stringType = SENSOR_STRING_TYPE_ACCELEROMETER,
        .requiredPermission = "",
        .maxDelay = 200000,
        .flags = SENSOR_FLAG_CONTINUOUS_MODE,
        .reserved = {0, 0},
    },
    {
        .name = "PlayStation Vita Gyroscope",
        .vendor = "Sony / LinuxOnVita",
        .version = 1,
        .handle = VITA_HANDLE_GYRO,
        .type = SENSOR_TYPE_GYROSCOPE,
        .maxRange = 34.9066f,
        .resolution = VITA_GYRO_SCALE_DEF,
        .power = 3.5f,
        .minDelay = 10000,
        .fifoReservedEventCount = 0,
        .fifoMaxEventCount = 0,
        .stringType = SENSOR_STRING_TYPE_GYROSCOPE,
        .requiredPermission = "",
        .maxDelay = 200000,
        .flags = SENSOR_FLAG_CONTINUOUS_MODE,
        .reserved = {0, 0},
    },
    {
        .name = "PlayStation Vita Magnetometer",
        .vendor = "Sony / LinuxOnVita",
        .version = 1,
        .handle = VITA_HANDLE_MAGN,
        .type = SENSOR_TYPE_MAGNETIC_FIELD,
        .maxRange = 4900.0f,
        .resolution = 0.0375f,
        .power = 0.3f,
        .minDelay = 20000,
        .fifoReservedEventCount = 0,
        .fifoMaxEventCount = 0,
        .stringType = SENSOR_STRING_TYPE_MAGNETIC_FIELD,
        .requiredPermission = "",
        .maxDelay = 200000,
        .flags = SENSOR_FLAG_CONTINUOUS_MODE,
        .reserved = {0, 0},
    },
};

static int g_discovered = 0;
static char g_iio_dir[64];
static int g_has_iio = 0;
static int g_has_magn = 0;
static float g_accel_scale = VITA_ACCEL_SCALE_DEF;
static float g_gyro_scale = VITA_GYRO_SCALE_DEF;
static float g_magn_scale_ut = VITA_MAGN_SCALE_DEF_G * 100.0f;
static struct sensor_t g_active_list[VITA_SENSOR_COUNT];
static int g_active_count = 0;
static pthread_mutex_t g_disc_lock = PTHREAD_MUTEX_INITIALIZER;

static int read_sysfs_str(const char *path, char *buf, size_t len) {
    int fd;
    ssize_t n;

    fd = open(path, O_RDONLY);
    if (fd < 0) {
        return -errno;
    }
    n = read(fd, buf, len - 1U);
    close(fd);
    if (n <= 0) {
        return -EIO;
    }
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) {
        buf[--n] = '\0';
    }
    return 0;
}

static int read_sysfs_float(const char *dir, const char *attr, float *out) {
    char path[128];
    char buf[64];
    char *end = NULL;
    float v;

    snprintf(path, sizeof(path), "%s/%s", dir, attr);
    if (read_sysfs_str(path, buf, sizeof(buf)) != 0) {
        return -1;
    }
    errno = 0;
    v = strtof(buf, &end);
    if (errno != 0 || end == buf || !isfinite(v) || v <= 0.0f) {
        return -1;
    }
    *out = v;
    return 0;
}

static int read_sysfs_int(const char *dir, const char *attr, int *out) {
    char path[128];
    char buf[64];
    char *end = NULL;
    long v;

    snprintf(path, sizeof(path), "%s/%s", dir, attr);
    if (read_sysfs_str(path, buf, sizeof(buf)) != 0) {
        return -1;
    }
    errno = 0;
    v = strtol(buf, &end, 10);
    if (errno != 0 || end == buf) {
        return -1;
    }
    *out = (int)v;
    return 0;
}

static void discover_iio_device(void) {
    int i;
    char candidate[64];
    char fallback[64];
    int found_fallback = 0;

    pthread_mutex_lock(&g_disc_lock);
    if (g_discovered) {
        pthread_mutex_unlock(&g_disc_lock);
        return;
    }
    g_discovered = 1;
    g_has_iio = 0;
    g_has_magn = 0;
    g_active_count = 0;
    g_iio_dir[0] = '\0';
    fallback[0] = '\0';

    for (i = 0; i < 8; ++i) {
        char name_path[128];
        char accel_path[128];
        char name_buf[64];

        snprintf(candidate, sizeof(candidate), "/sys/bus/iio/devices/iio:device%d", i);
        snprintf(name_path, sizeof(name_path), "%s/name", candidate);
        if (read_sysfs_str(name_path, name_buf, sizeof(name_buf)) == 0 &&
            strstr(name_buf, "vita-motion") != NULL) {
            snprintf(g_iio_dir, sizeof(g_iio_dir), "%s", candidate);
            g_has_iio = 1;
            break;
        }
        if (!found_fallback) {
            snprintf(accel_path, sizeof(accel_path), "%s/in_accel_x_raw", candidate);
            if (access(accel_path, R_OK) == 0) {
                snprintf(fallback, sizeof(fallback), "%s", candidate);
                found_fallback = 1;
            }
        }
    }

    if (!g_has_iio && found_fallback) {
        snprintf(g_iio_dir, sizeof(g_iio_dir), "%s", fallback);
        g_has_iio = 1;
    }

    if (g_has_iio) {
        char magn_path[128];
        float s = 0.0f;

        if (read_sysfs_float(g_iio_dir, "in_accel_scale", &s) == 0) {
            g_accel_scale = s;
        }
        if (read_sysfs_float(g_iio_dir, "in_anglvel_scale", &s) == 0) {
            g_gyro_scale = s;
        }
        if (read_sysfs_float(g_iio_dir, "in_magn_scale", &s) == 0) {
            /* Convert Gauss/LSB to Android microTesla/LSB */
            g_magn_scale_ut = s * 100.0f;
        }

        snprintf(magn_path, sizeof(magn_path), "%s/in_magn_x_raw", g_iio_dir);
        g_has_magn = (access(magn_path, R_OK) == 0) ? 1 : 0;

        g_active_list[g_active_count] = g_sensor_defs[VITA_IDX_ACCEL];
        g_active_list[g_active_count].resolution = g_accel_scale;
        g_active_count++;

        g_active_list[g_active_count] = g_sensor_defs[VITA_IDX_GYRO];
        g_active_list[g_active_count].resolution = g_gyro_scale;
        g_active_count++;

        if (g_has_magn) {
            g_active_list[g_active_count] = g_sensor_defs[VITA_IDX_MAGN];
            g_active_list[g_active_count].resolution = g_magn_scale_ut;
            g_active_count++;
        }

        ALOGI("Detected vita-motion IIO at %s (sensors=%d, magn=%d)",
              g_iio_dir, g_active_count, g_has_magn);
    } else {
        ALOGI("No vita-motion IIO device found; exposing 0 sensors (normal on PSTV)");
    }

    pthread_mutex_unlock(&g_disc_lock);
}

static int64_t now_ns(clockid_t clk) {
    struct timespec ts;
    if (clock_gettime(clk, &ts) != 0) {
        return 0;
    }
    return ((int64_t)ts.tv_sec * 1000000000LL) + (int64_t)ts.tv_nsec;
}

static int handle_to_index(const struct vita_sensors_ctx *ctx, int handle) {
    if (handle == VITA_HANDLE_ACCEL && ctx->has_iio) {
        return VITA_IDX_ACCEL;
    }
    if (handle == VITA_HANDLE_GYRO && ctx->has_iio) {
        return VITA_IDX_GYRO;
    }
    if (handle == VITA_HANDLE_MAGN && ctx->has_iio && ctx->has_magn) {
        return VITA_IDX_MAGN;
    }
    return -1;
}

static int64_t clamp_period_ns(int idx, int64_t ns) {
    int64_t min_ns = (idx == VITA_IDX_MAGN) ? VITA_MIN_MAGN_PERIOD_NS : VITA_MIN_PERIOD_NS;
    if (ns < min_ns) {
        return min_ns;
    }
    if (ns > VITA_MAX_PERIOD_NS) {
        return VITA_MAX_PERIOD_NS;
    }
    return ns;
}

static int read_vector_event(const struct vita_sensors_ctx *ctx, int idx,
                             sensors_event_t *ev) {
    const char *ax = NULL;
    const char *ay = NULL;
    const char *az = NULL;
    float scale = 1.0f;
    int rx = 0, ry = 0, rz = 0;

    memset(ev, 0, sizeof(*ev));
    ev->version = sizeof(sensors_event_t);
    ev->timestamp = now_ns(CLOCK_BOOTTIME);

    if (idx == VITA_IDX_ACCEL) {
        ax = "in_accel_x_raw";
        ay = "in_accel_y_raw";
        az = "in_accel_z_raw";
        scale = ctx->accel_scale;
        ev->sensor = VITA_HANDLE_ACCEL;
        ev->type = SENSOR_TYPE_ACCELEROMETER;
        ev->acceleration.status = SENSOR_STATUS_ACCURACY_MEDIUM;
    } else if (idx == VITA_IDX_GYRO) {
        ax = "in_anglvel_x_raw";
        ay = "in_anglvel_y_raw";
        az = "in_anglvel_z_raw";
        scale = ctx->gyro_scale;
        ev->sensor = VITA_HANDLE_GYRO;
        ev->type = SENSOR_TYPE_GYROSCOPE;
        ev->gyro.status = SENSOR_STATUS_ACCURACY_MEDIUM;
    } else if (idx == VITA_IDX_MAGN) {
        ax = "in_magn_x_raw";
        ay = "in_magn_y_raw";
        az = "in_magn_z_raw";
        scale = ctx->magn_scale_ut;
        ev->sensor = VITA_HANDLE_MAGN;
        ev->type = SENSOR_TYPE_MAGNETIC_FIELD;
        ev->magnetic.status = SENSOR_STATUS_ACCURACY_MEDIUM;
    } else {
        return -EINVAL;
    }

    if (read_sysfs_int(ctx->iio_dir, ax, &rx) != 0 ||
        read_sysfs_int(ctx->iio_dir, ay, &ry) != 0 ||
        read_sysfs_int(ctx->iio_dir, az, &rz) != 0) {
        return -EIO;
    }

    ev->data[0] = (float)rx * scale;
    ev->data[1] = (float)ry * scale;
    ev->data[2] = (float)rz * scale;
    return 0;
}

static int vita_activate(struct sensors_poll_device_t *dev, int handle, int enabled) {
    struct vita_sensors_ctx *ctx = (struct vita_sensors_ctx *)dev;
    int idx;

    if (!ctx) {
        return -EINVAL;
    }
    pthread_mutex_lock(&ctx->lock);
    idx = handle_to_index(ctx, handle);
    if (idx < 0) {
        pthread_mutex_unlock(&ctx->lock);
        return -EINVAL;
    }
    ctx->enabled[idx] = enabled ? 1 : 0;
    if (enabled) {
        ctx->next_sample_ns[idx] = now_ns(CLOCK_MONOTONIC);
    }
    pthread_cond_broadcast(&ctx->cond);
    pthread_mutex_unlock(&ctx->lock);
    return 0;
}

static int vita_set_delay(struct sensors_poll_device_t *dev, int handle,
                          int64_t sampling_period_ns) {
    struct vita_sensors_ctx *ctx = (struct vita_sensors_ctx *)dev;
    int idx;

    if (!ctx) {
        return -EINVAL;
    }
    pthread_mutex_lock(&ctx->lock);
    idx = handle_to_index(ctx, handle);
    if (idx < 0) {
        pthread_mutex_unlock(&ctx->lock);
        return -EINVAL;
    }
    ctx->period_ns[idx] = clamp_period_ns(idx, sampling_period_ns);
    pthread_cond_broadcast(&ctx->cond);
    pthread_mutex_unlock(&ctx->lock);
    return 0;
}

static int vita_batch(struct sensors_poll_device_1 *dev, int handle, int flags,
                      int64_t sampling_period_ns, int64_t max_report_latency_ns) {
    (void)flags;
    (void)max_report_latency_ns;
    return vita_set_delay(&dev->v0, handle, sampling_period_ns);
}

static int vita_flush(struct sensors_poll_device_1 *dev, int handle) {
    struct vita_sensors_ctx *ctx = (struct vita_sensors_ctx *)dev;
    int idx;

    if (!ctx) {
        return -EINVAL;
    }
    pthread_mutex_lock(&ctx->lock);
    idx = handle_to_index(ctx, handle);
    if (idx < 0) {
        pthread_mutex_unlock(&ctx->lock);
        return -EINVAL;
    }
    ctx->flush_pending[idx]++;
    pthread_cond_broadcast(&ctx->cond);
    pthread_mutex_unlock(&ctx->lock);
    return 0;
}

static int vita_poll(struct sensors_poll_device_t *dev, sensors_event_t *data, int count) {
    struct vita_sensors_ctx *ctx = (struct vita_sensors_ctx *)dev;
    int emitted = 0;

    if (!ctx || !data || count <= 0) {
        return -EINVAL;
    }

    pthread_mutex_lock(&ctx->lock);
    while (!ctx->closing) {
        int i;
        int any_enabled = 0;
        int64_t earliest_ns = 0;
        int64_t cur_ns;

        for (i = 0; i < VITA_SENSOR_COUNT && emitted < count; ++i) {
            while (ctx->flush_pending[i] > 0 && emitted < count) {
                sensors_event_t *ev = &data[emitted++];
                memset(ev, 0, sizeof(*ev));
                ev->version = META_DATA_VERSION;
                ev->type = SENSOR_TYPE_META_DATA;
                ev->meta_data.what = META_DATA_FLUSH_COMPLETE;
                ev->meta_data.sensor = g_sensor_defs[i].handle;
                ctx->flush_pending[i]--;
            }
        }
        if (emitted > 0) {
            pthread_mutex_unlock(&ctx->lock);
            return emitted;
        }

        cur_ns = now_ns(CLOCK_MONOTONIC);
        for (i = 0; i < VITA_SENSOR_COUNT; ++i) {
            if (!ctx->enabled[i]) {
                continue;
            }
            any_enabled = 1;
            if (cur_ns >= ctx->next_sample_ns[i] && emitted < count) {
                sensors_event_t ev;
                ctx->next_sample_ns[i] = cur_ns + ctx->period_ns[i];
                if (read_vector_event(ctx, i, &ev) == 0) {
                    data[emitted++] = ev;
                }
            }
            if (earliest_ns == 0 || ctx->next_sample_ns[i] < earliest_ns) {
                earliest_ns = ctx->next_sample_ns[i];
            }
        }
        if (emitted > 0) {
            pthread_mutex_unlock(&ctx->lock);
            return emitted;
        }

        if (!any_enabled) {
            pthread_cond_wait(&ctx->cond, &ctx->lock);
        } else {
            struct timespec ts;
            if (earliest_ns < cur_ns) {
                earliest_ns = cur_ns + 1000000LL;
            }
            ts.tv_sec = (time_t)(earliest_ns / 1000000000LL);
            ts.tv_nsec = (long)(earliest_ns % 1000000000LL);
            pthread_cond_timedwait(&ctx->cond, &ctx->lock, &ts);
        }
    }

    pthread_mutex_unlock(&ctx->lock);
    return 0;
}

static int vita_close(struct hw_device_t *dev) {
    struct vita_sensors_ctx *ctx = (struct vita_sensors_ctx *)dev;

    if (!ctx) {
        return 0;
    }
    pthread_mutex_lock(&ctx->lock);
    ctx->closing = 1;
    pthread_cond_broadcast(&ctx->cond);
    pthread_mutex_unlock(&ctx->lock);

    pthread_cond_destroy(&ctx->cond);
    pthread_mutex_destroy(&ctx->lock);
    free(ctx);
    return 0;
}

static int vita_open_sensors(const struct hw_module_t *module, const char *name,
                             struct hw_device_t **device) {
    struct vita_sensors_ctx *ctx;
    pthread_condattr_t cattr;
    int i;

    (void)name;
    if (!device) {
        return -EINVAL;
    }

    discover_iio_device();

    ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        return -ENOMEM;
    }

    pthread_mutex_init(&ctx->lock, NULL);
    pthread_condattr_init(&cattr);
    pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC);
    pthread_cond_init(&ctx->cond, &cattr);
    pthread_condattr_destroy(&cattr);

    snprintf(ctx->iio_dir, sizeof(ctx->iio_dir), "%s", g_iio_dir);
    ctx->has_iio = g_has_iio;
    ctx->has_magn = g_has_magn;
    ctx->accel_scale = g_accel_scale;
    ctx->gyro_scale = g_gyro_scale;
    ctx->magn_scale_ut = g_magn_scale_ut;

    for (i = 0; i < VITA_SENSOR_COUNT; ++i) {
        ctx->period_ns[i] = VITA_DEFAULT_PERIOD_NS;
    }

    ctx->dev.common.tag = HARDWARE_DEVICE_TAG;
    ctx->dev.common.version = SENSORS_DEVICE_API_VERSION_1_3;
    ctx->dev.common.module = (struct hw_module_t *)module;
    ctx->dev.common.close = vita_close;

    ctx->dev.activate = vita_activate;
    ctx->dev.setDelay = vita_set_delay;
    ctx->dev.poll = vita_poll;
    ctx->dev.batch = vita_batch;
    ctx->dev.flush = vita_flush;

    *device = &ctx->dev.common;
    return 0;
}

static int vita_get_sensors_list(struct sensors_module_t *module,
                                 struct sensor_t const **list) {
    (void)module;
    discover_iio_device();
    if (!list) {
        return 0;
    }
    *list = g_active_list;
    return g_active_count;
}

static struct hw_module_methods_t vita_sensors_module_methods = {
    .open = vita_open_sensors,
};

struct sensors_module_t HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = SENSORS_MODULE_API_VERSION_0_1,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = SENSORS_HARDWARE_MODULE_ID,
        .name = "PlayStation Vita Sensors HAL",
        .author = "AndroidOnVita",
        .methods = &vita_sensors_module_methods,
    },
    .get_sensors_list = vita_get_sensors_list,
    .set_operation_mode = NULL,
};
