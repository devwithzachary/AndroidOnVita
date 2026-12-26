/* SPDX-License-Identifier: MIT */
/*
 * Minimal memtrack HAL for PlayStation Vita (DRM/SGX543 GPU mappings).
 * Scans /proc/<pid>/smaps for /dev/dri/renderD128 (GL) and /dev/dri/card0
 * (graphics) RSS totals so dumpsys meminfo reports GPU usage cleanly.
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <hardware/hardware.h>
#include <hardware/memtrack.h>

static int vita_memtrack_init(const struct memtrack_module *module) {
    (void)module;
    return 0;
}

static size_t scan_dri_smaps_bytes(pid_t pid, const char *target_path) {
    char path[64];
    char line[512];
    FILE *fp;
    int in_match = 0;
    size_t total_kb = 0U;

    snprintf(path, sizeof(path), "/proc/%d/smaps", (int)pid);
    fp = fopen(path, "r");
    if (!fp) {
        return 0U;
    }

    while (fgets(line, (int)sizeof(line), fp) != NULL) {
        /* Mapping header lines contain '-' in the address range near the start */
        if (strchr(line, '/') != NULL && line[0] >= '0' && line[0] <= 'f') {
            in_match = (strstr(line, target_path) != NULL) ? 1 : 0;
        } else if (in_match && strncmp(line, "Rss:", 4) == 0) {
            unsigned long kb = 0UL;
            if (sscanf(line + 4, "%lu", &kb) == 1) {
                total_kb += (size_t)kb;
            }
        }
    }

    fclose(fp);
    return total_kb * 1024U;
}

static int vita_memtrack_get_memory(const struct memtrack_module *module,
                                    pid_t pid,
                                    int type,
                                    struct memtrack_record *records,
                                    size_t *num_records) {
    const char *target_path = NULL;

    (void)module;
    if (!num_records) {
        return -EINVAL;
    }

    if (type == MEMTRACK_TYPE_GL) {
        target_path = "/dev/dri/renderD128";
    } else if (type == MEMTRACK_TYPE_GRAPHICS) {
        target_path = "/dev/dri/card0";
    } else {
        return -ENODEV;
    }

    if (*num_records == 0U) {
        *num_records = 1U;
        return 0;
    }

    if (!records) {
        return -EINVAL;
    }

    *num_records = 1U;
    records[0].size_in_bytes = 0U;
    records[0].flags = MEMTRACK_FLAG_SMAPS_ACCOUNTED |
                       MEMTRACK_FLAG_PRIVATE |
                       MEMTRACK_FLAG_DEDICATED |
                       MEMTRACK_FLAG_NONSECURE;
    records[0].size_in_bytes = scan_dri_smaps_bytes(pid, target_path);
    return 0;
}

static struct hw_module_methods_t vita_memtrack_module_methods = {
    .open = NULL,
};

struct memtrack_module HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = MEMTRACK_MODULE_API_VERSION_0_1,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = MEMTRACK_HARDWARE_MODULE_ID,
        .name = "PlayStation Vita Memtrack HAL",
        .author = "AndroidOnVita",
        .methods = &vita_memtrack_module_methods,
    },
    .init = vita_memtrack_init,
    .getMemory = vita_memtrack_get_memory,
};
