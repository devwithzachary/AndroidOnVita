/* SPDX-License-Identifier: MIT */
/*
 * Lights HAL for PlayStation Vita:
 * - PS Vita 2000 (Slim LCD): dynamic I2C PWM backlight via /dev/i2c-1 (0x64)
 * - PS Vita 1000 (OLED) & PSTV (HDMI): no runtime PWM backlight
 * - PS Button Blue LED: /sys/class/leds/gpio-led-ps-button-blue/brightness
 */

#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <hardware/hardware.h>
#include <hardware/lights.h>
#include <log/log.h>

#define VITA_I2C_DEV            "/dev/i2c-1"
#define VITA_BL_I2C_ADDR        0x64
#define VITA_BL_REG_PWM         0x05
#define VITA_BL_REG_ENABLE      0x0e
#define VITA_PS_LED_PATH        "/sys/class/leds/gpio-led-ps-button-blue/brightness"
#define VITA_DT_MODEL_PATH      "/proc/device-tree/model"

enum vita_model {
    MODEL_VITA1000 = 0,
    MODEL_VITA2000 = 1,
    MODEL_PSTV = 2
};

static pthread_mutex_t g_lights_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_model = -1;

static int detect_vita_model(void) {
    char buf[128];
    int fd;
    ssize_t n;

    if (g_model >= 0)
        return g_model;

    g_model = MODEL_VITA1000;
    fd = open(VITA_DT_MODEL_PATH, O_RDONLY);
    if (fd >= 0) {
        memset(buf, 0, sizeof(buf));
        n = read(fd, buf, sizeof(buf) - 1U);
        close(fd);
        if (n > 0) {
            if (strstr(buf, "2000") || strstr(buf, "LCD") ||
                strstr(buf, "lcd") || strstr(buf, "Slim") ||
                strstr(buf, "slim")) {
                g_model = MODEL_VITA2000;
            } else if (strstr(buf, "TV") || strstr(buf, "tv") ||
                       strstr(buf, "Dolce") || strstr(buf, "dolce")) {
                g_model = MODEL_PSTV;
            }
        }
    }
    ALOGI("Detected hardware model=%d for lights.vita", g_model);
    return g_model;
}

static int i2c_write_reg(int fd, uint8_t reg, uint8_t val) {
    uint8_t msg[2] = {reg, val};
    return (write(fd, msg, 2) == 2) ? 0 : -errno;
}

static int rgb_to_brightness(const struct light_state_t *state) {
    unsigned int c = state->color & 0x00FFFFFFU;
    unsigned int r = (c >> 16) & 0xFFU;
    unsigned int g = (c >> 8) & 0xFFU;
    unsigned int b = c & 0xFFU;
    return (int)((77U * r + 150U * g + 29U * b) >> 8);
}

static int set_light_backlight(struct light_device_t *dev,
                               const struct light_state_t *state) {
    int model, brightness, fd, rc = 0;

    (void)dev;
    if (!state)
        return -EINVAL;
    if (state->brightnessMode == BRIGHTNESS_MODE_LOW_PERSISTENCE)
        return -ENOSYS;

    pthread_mutex_lock(&g_lights_lock);
    model = detect_vita_model();
    if (model != MODEL_VITA2000) {
        pthread_mutex_unlock(&g_lights_lock);
        return 0;
    }

    brightness = rgb_to_brightness(state);
    fd = open(VITA_I2C_DEV, O_RDWR);
    if (fd < 0) {
        rc = -errno;
        pthread_mutex_unlock(&g_lights_lock);
        return rc;
    }
    if (ioctl(fd, I2C_SLAVE, VITA_BL_I2C_ADDR) < 0) {
        rc = -errno;
        close(fd);
        pthread_mutex_unlock(&g_lights_lock);
        return rc;
    }

    if (brightness <= 0) {
        rc = i2c_write_reg(fd, VITA_BL_REG_PWM, 0x00);
        if (rc == 0)
            rc = i2c_write_reg(fd, VITA_BL_REG_ENABLE, 0x00);
    } else {
        uint8_t pwm = (uint8_t)(31 + (brightness * (255 - 31)) / 255);
        rc = i2c_write_reg(fd, VITA_BL_REG_ENABLE, 0x01);
        if (rc == 0)
            rc = i2c_write_reg(fd, VITA_BL_REG_PWM, pwm);
    }

    close(fd);
    pthread_mutex_unlock(&g_lights_lock);
    return rc;
}

static int set_light_ps_led(struct light_device_t *dev,
                            const struct light_state_t *state) {
    int fd;
    const char *val;

    (void)dev;
    if (!state)
        return -EINVAL;

    val = ((state->color & 0x00FFFFFFU) != 0U) ? "1" : "0";
    pthread_mutex_lock(&g_lights_lock);
    fd = open(VITA_PS_LED_PATH, O_WRONLY);
    if (fd >= 0) {
        ssize_t n = write(fd, val, 1);
        (void)n;
        close(fd);
    }
    pthread_mutex_unlock(&g_lights_lock);
    return 0;
}

static int set_light_noop(struct light_device_t *dev,
                          const struct light_state_t *state) {
    (void)dev;
    (void)state;
    return 0;
}

static int close_lights(struct hw_device_t *dev) {
    free(dev);
    return 0;
}

static int open_lights(const struct hw_module_t *module, const char *name,
                       struct hw_device_t **device) {
    int (*set_fn)(struct light_device_t *dev, const struct light_state_t *state);
    struct light_device_t *dev;

    if (strcmp(name, LIGHT_ID_BACKLIGHT) == 0) {
        set_fn = set_light_backlight;
    } else if (strcmp(name, LIGHT_ID_NOTIFICATIONS) == 0 ||
               strcmp(name, LIGHT_ID_ATTENTION) == 0 ||
               strcmp(name, LIGHT_ID_BATTERY) == 0) {
        set_fn = set_light_ps_led;
    } else if (strcmp(name, LIGHT_ID_BUTTONS) == 0 ||
               strcmp(name, LIGHT_ID_KEYBOARD) == 0 ||
               strcmp(name, LIGHT_ID_BLUETOOTH) == 0 ||
               strcmp(name, LIGHT_ID_WIFI) == 0) {
        set_fn = set_light_noop;
    } else {
        return -EINVAL;
    }

    dev = calloc(1, sizeof(*dev));
    if (!dev)
        return -ENOMEM;

    dev->common.tag = HARDWARE_DEVICE_TAG;
    dev->common.version = LIGHTS_DEVICE_API_VERSION_2_0;
    dev->common.module = (struct hw_module_t *)module;
    dev->common.close = close_lights;
    dev->set_light = set_fn;

    *device = (struct hw_device_t *)dev;
    return 0;
}

static struct hw_module_methods_t vita_lights_methods = {
    .open = open_lights,
};

struct hw_module_t HAL_MODULE_INFO_SYM = {
    .tag = HARDWARE_MODULE_TAG,
    .module_api_version = 1,
    .hal_api_version = 0,
    .id = LIGHTS_HARDWARE_MODULE_ID,
    .name = "PlayStation Vita Lights HAL",
    .author = "AndroidOnVita",
    .methods = &vita_lights_methods,
};
