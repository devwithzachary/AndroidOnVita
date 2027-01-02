/*
 * AndroidOnVita - PlayStation Vita Android Bootstrapper & Installer
 *
 * Original kplugin loader by xerpi (2016)
 * Linux theming and file checks by CreepNT (2018)
 * Updates by DvaMishkiLapa (2020)
 * Storage mount selection and on-device installer by DevWithZachary (2026)
 * Touchscreen Graphical UI Overhaul by DevWithZachary (2026)
 *
 * Licensed under the GNU General Public License v3.0 (GPL-3.0)
 */

#include "gui.h"
#include "updater.h"

#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/io/devctl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/vshbridge.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <taihen.h>

#define COLOR_BLACK   0xFF000000
#define COLOR_RED     0xFF0000FF
#define COLOR_GREEN   0xFFFF0000
#define COLOR_YELLOW  0xFF00FFFF
#define COLOR_BLUE    0xFF00FF00
#define COLOR_CYAN    0xFFFFFF00
#define COLOR_WHITE   0xFFFFFFFF
#define COLOR_GREY    0xFF808080

#define CONFIG_DIR_UR0 "ur0:data/AndroidOnVita"
#define CONFIG_PATH_UR0 "ur0:data/AndroidOnVita/mount.cfg"
#define CONFIG_DIR_UX0 "ux0:data/AndroidOnVita"
#define CONFIG_PATH_UX0 "ux0:data/AndroidOnVita/mount.cfg"

#define LOG_PATH_UX0 "ux0:data/AndroidOnVita/boot_debug.log"
#define LOG_PATH_UR0 "ur0:data/AndroidOnVita/boot_debug.log"

typedef struct {
  const char *name;
  const char *label;
  int is_mounted;
  int is_supported;
  int is_sony_mc;
  char block_reason[96];
  uint64_t total_bytes;
  uint64_t free_bytes;
} MountEntry;

static MountEntry g_mounts[] = {
    {"ux0:", "SD2Vita / Main Storage", 0, 0, 0, "", 0, 0},
    {"ur0:", "Internal eMMC Storage", 0, 0, 0, "", 0, 0},
    {"uma0:", "USB / Secondary Storage", 0, 0, 0, "", 0, 0},
    {"imc0:", "Internal System Memory", 0, 0, 0, "", 0, 0},
    {"xmc0:", "Sony Memory Card", 0, 0, 1, "", 0, 0},
};
#define NUM_MOUNTS (sizeof(g_mounts) / sizeof(g_mounts[0]))
static int g_selected_mount_idx = 0;
static int g_show_all_drives = 0; /* 0 = show mounted only by default, 1 = show all */

typedef struct {
  const char *src_rel;
  const char *dst_rel;
  int is_mandatory;
  int overwrite_if_exists;
} BundleFile;

static const BundleFile g_bundle_files[] = {
    {"baremetal-loader.skprx", "baremetal-loader.skprx", 1, 1},
    {"baremetal-loader_360.skprx", "baremetal-loader_360.skprx", 0, 1},
    {"payload.bin", "payload.bin", 1, 1},
    {"zImage", "zImage", 1, 1},
    {"vita.dtb", "vita.dtb", 1, 1},
    {"vita1000.dtb", "vita1000.dtb", 0, 1},
    {"vita2000.dtb", "vita2000.dtb", 0, 1},
    {"pstv.dtb", "pstv.dtb", 0, 1},
    {"wpa_supplicant.conf", "wpa_supplicant.conf", 0, 0},
};

typedef struct {
  int kernel_present;
  int dtb_present;
  int payload_present;
  int loader_present;
  int wifi_present;
  int vip_fw_present;
  int system_img_present;
  int vendor_img_present;
  int userdata_img_present;
  int cache_img_present;
  int version_mismatch;
  char installed_version[32];
} MountFileStatus;

/* Configurable userdata.img presets (MB) */
static const unsigned int kUserdataSizesMb[] = {2048U, 3072U, 4096U, 6144U, 8192U};
static const char *const kUserdataLabels[] = {"2G", "3G", "4G", "6G", "8G"};
#define NUM_USERDATA_SIZES 5
static int g_userdata_size_idx = 1; /* Default 3 GB */

static void sync_userdata_size_from_mount(const char *mount) {
  unsigned int cfg_mb = get_configured_userdata_mb(mount);
  int best_idx = 1;
  unsigned int best_diff = 0xFFFFFFFFU;

  for (int i = 0; i < NUM_USERDATA_SIZES; i++) {
    unsigned int d = (kUserdataSizesMb[i] >= cfg_mb)
                         ? (kUserdataSizesMb[i] - cfg_mb)
                         : (cfg_mb - kUserdataSizesMb[i]);
    if (d < best_diff) {
      best_diff = d;
      best_idx = i;
    }
  }
  g_userdata_size_idx = best_idx;
}

static void set_userdata_size_idx(const char *mount, int idx) {
  if (idx < 0) idx = NUM_USERDATA_SIZES - 1;
  if (idx >= NUM_USERDATA_SIZES) idx = 0;
  g_userdata_size_idx = idx;
  save_configured_userdata_mb(mount, kUserdataSizesMb[g_userdata_size_idx]);
}

/* Persistent Boot Debug Logging */
static SceUID g_debug_log_fd = -1;
static char g_active_log_path[128] = LOG_PATH_UX0;

static void debug_log_init(void) {
  sceIoMkdir("ux0:data", 0777);
  sceIoMkdir("ux0:data/AndroidOnVita", 0777);
  sceIoMkdir("ur0:data", 0777);
  sceIoMkdir("ur0:data/AndroidOnVita", 0777);

  if (g_debug_log_fd >= 0) {
    sceIoClose(g_debug_log_fd);
    g_debug_log_fd = -1;
  }

  g_debug_log_fd = sceIoOpen(LOG_PATH_UX0,
                             SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (g_debug_log_fd >= 0) {
    snprintf(g_active_log_path, sizeof(g_active_log_path), "%s", LOG_PATH_UX0);
  } else {
    g_debug_log_fd = sceIoOpen(LOG_PATH_UR0,
                               SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (g_debug_log_fd >= 0) {
      snprintf(g_active_log_path, sizeof(g_active_log_path), "%s",
               LOG_PATH_UR0);
    }
  }
}

static void debug_log_printf(uint32_t color, const char *fmt, ...) {
  (void)color;
  char buf[512];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);

  if (g_debug_log_fd >= 0) {
    sceIoWrite(g_debug_log_fd, buf, strlen(buf));
    sceIoSyncByFd(g_debug_log_fd, 0);
  } else {
    SceUID fd = sceIoOpen(g_active_log_path,
                          SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
    if (fd >= 0) {
      sceIoWrite(fd, buf, strlen(buf));
      sceIoSyncByFd(fd, 0);
      sceIoClose(fd);
    }
  }
}

static void debug_log_close(void) {
  if (g_debug_log_fd >= 0) {
    sceIoSyncByFd(g_debug_log_fd, 0);
    sceIoClose(g_debug_log_fd);
    g_debug_log_fd = -1;
  }
}

static int file_exists(const char *path) {
  SceIoStat stat;
  if (sceIoGetstat(path, &stat) >= 0) {
    return 1;
  }
  return 0;
}

static int inspect_file(const char *path, uint64_t *out_size,
                        int *out_readable) {
  if (out_size)
    *out_size = 0;
  if (out_readable)
    *out_readable = 0;

  SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
  if (fd < 0) {
    return fd;
  }
  if (out_readable)
    *out_readable = 1;

  SceOff sz = sceIoLseek(fd, 0, SCE_SEEK_END);
  if (sz >= 0 && out_size) {
    *out_size = (uint64_t)sz;
  }
  sceIoClose(fd);
  return 0;
}

static int dir_exists(const char *path) {
  SceUID dfd = sceIoDopen(path);
  if (dfd >= 0) {
    sceIoDclose(dfd);
    return 1;
  }
  return 0;
}

static int mount_partition(const char *mount_name) {
  SceVshMountId id;
  if (strcmp(mount_name, "ur0:") == 0)
    return 0;
  else if (strcmp(mount_name, "ux0:") == 0)
    id = SCE_VSH_MOUNT_UX0;
  else if (strcmp(mount_name, "xmc0:") == 0)
    id = SCE_VSH_MOUNT_XMC0;
  else if (strcmp(mount_name, "uma0:") == 0)
    id = SCE_VSH_MOUNT_UMA0;
  else if (strcmp(mount_name, "imc0:") == 0)
    id = SCE_VSH_MOUNT_IMC0;
  else
    return -1;

  char buf[0x100];
  memset(buf, 0, sizeof(buf));
  return _vshIoMount(id, NULL, 2, buf);
}

static int str_contains_ci(const char *haystack, const char *needle) {
  if (!haystack || !needle || !needle[0]) return 0;
  size_t nlen = strlen(needle);
  for (const char *p = haystack; *p; p++) {
    size_t i = 0;
    while (i < nlen && p[i]) {
      unsigned char a = (unsigned char)p[i];
      unsigned char b = (unsigned char)needle[i];
      if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + ('a' - 'A'));
      if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + ('a' - 'A'));
      if (a != b) break;
      i++;
    }
    if (i == nlen) return 1;
  }
  return 0;
}

static void detect_sd2vita_config(int *has_sd2vita_plugin, int *mcd_on_ux0, int *mcd_on_uma0) {
  static const char *const cfg_paths[] = {
      "ur0:tai/config.txt",
      "ur0:tai/boot_config.txt",
      "ux0:tai/config.txt",
  };
  static char buf[8192];

  *has_sd2vita_plugin = 0;
  *mcd_on_ux0 = 0;
  *mcd_on_uma0 = 0;

  for (size_t i = 0; i < sizeof(cfg_paths) / sizeof(cfg_paths[0]); i++) {
    SceUID fd = sceIoOpen(cfg_paths[i], SCE_O_RDONLY, 0);
    if (fd >= 0) {
      memset(buf, 0, sizeof(buf));
      int rd = sceIoRead(fd, buf, sizeof(buf) - 1);
      sceIoClose(fd);
      if (rd > 0) {
        if (str_contains_ci(buf, "yamt") ||
            str_contains_ci(buf, "storagemgr") ||
            str_contains_ci(buf, "gamesd") ||
            str_contains_ci(buf, "usbmc")) {
          *has_sd2vita_plugin = 1;
        }
      }
    }
  }

  SceUID sfd = sceIoOpen("ur0:tai/storage_config.txt", SCE_O_RDONLY, 0);
  if (sfd >= 0) {
    memset(buf, 0, sizeof(buf));
    int rd = sceIoRead(sfd, buf, sizeof(buf) - 1);
    sceIoClose(sfd);
    if (rd > 0) {
      if (str_contains_ci(buf, "MCD=ux0")) *mcd_on_ux0 = 1;
      if (str_contains_ci(buf, "MCD=uma0")) *mcd_on_uma0 = 1;
    }
  }
}

static void refresh_mounts(void) {
  int xmc_idx = -1;
  int has_sd2vita_plugin = 0;
  int mcd_on_ux0 = 0;
  int mcd_on_uma0 = 0;
  int mc_inserted = (vshMemoryCardGetCardInsertState() == 1);

  detect_sd2vita_config(&has_sd2vita_plugin, &mcd_on_ux0, &mcd_on_uma0);

  for (size_t i = 0; i < NUM_MOUNTS; i++) {
    g_mounts[i].is_mounted = 0;
    g_mounts[i].is_supported = 0;
    g_mounts[i].is_sony_mc = (strcmp(g_mounts[i].name, "xmc0:") == 0);
    g_mounts[i].block_reason[0] = '\0';
    g_mounts[i].total_bytes = 0;
    g_mounts[i].free_bytes = 0;

    if (strcmp(g_mounts[i].name, "xmc0:") == 0) {
      xmc_idx = (int)i;
    }

    SceIoDevInfo info;
    memset(&info, 0, sizeof(info));
    int res =
        sceIoDevctl(g_mounts[i].name, 0x3001, NULL, 0, &info, sizeof(info));
    if (res >= 0 && info.max_size > 0) {
      g_mounts[i].is_mounted = 1;
      g_mounts[i].total_bytes = (uint64_t)info.max_size;
      g_mounts[i].free_bytes = (uint64_t)info.free_size;
    } else {
      char path[32];
      snprintf(path, sizeof(path), "%s/", g_mounts[i].name);
      if (dir_exists(path) || dir_exists(g_mounts[i].name)) {
        g_mounts[i].is_mounted = 1;
      }
    }
  }

  for (size_t i = 0; i < NUM_MOUNTS; i++) {
    const char *m = g_mounts[i].name;
    if (strcmp(m, "xmc0:") == 0) {
      g_mounts[i].is_supported = 0;
      g_mounts[i].is_sony_mc = 1;
      snprintf(g_mounts[i].block_reason, sizeof(g_mounts[i].block_reason),
               "Sony Memory Card unsupported (MSIF driver pending)");
    } else if (strcmp(m, "ur0:") == 0 || strcmp(m, "imc0:") == 0) {
      g_mounts[i].is_supported = 0;
      snprintf(g_mounts[i].block_reason, sizeof(g_mounts[i].block_reason),
               "Internal memory too small (SD2Vita 4 GB+ required)");
    } else if (!g_mounts[i].is_mounted) {
      g_mounts[i].is_supported = 0;
      snprintf(g_mounts[i].block_reason, sizeof(g_mounts[i].block_reason),
               "Partition not mounted");
    } else if (strcmp(m, "ux0:") == 0) {
      if (xmc_idx >= 0 && g_mounts[xmc_idx].is_mounted &&
          g_mounts[i].total_bytes > 0 &&
          g_mounts[i].total_bytes == g_mounts[xmc_idx].total_bytes &&
          g_mounts[i].free_bytes == g_mounts[xmc_idx].free_bytes) {
        g_mounts[i].is_supported = 0;
        g_mounts[i].is_sony_mc = 1;
        snprintf(g_mounts[i].block_reason, sizeof(g_mounts[i].block_reason),
                 "Sony Memory Card on ux0: (SD2Vita required)");
      } else if (mcd_on_ux0) {
        g_mounts[i].is_supported = 0;
        g_mounts[i].is_sony_mc = 1;
        snprintf(g_mounts[i].block_reason, sizeof(g_mounts[i].block_reason),
                 "StorageMgr MCD=ux0 (Sony Memory Card unsupported)");
      } else if (mc_inserted && !has_sd2vita_plugin) {
        g_mounts[i].is_supported = 0;
        g_mounts[i].is_sony_mc = 1;
        snprintf(g_mounts[i].block_reason, sizeof(g_mounts[i].block_reason),
                 "Sony Memory Card detected (no SD2Vita plugin)");
      } else if (g_mounts[i].total_bytes > 0 &&
                 g_mounts[i].total_bytes <= 1800ULL * 1024ULL * 1024ULL) {
        g_mounts[i].is_supported = 0;
        snprintf(g_mounts[i].block_reason, sizeof(g_mounts[i].block_reason),
                 "Internal 1 GB memory on ux0: (SD2Vita required)");
      } else {
        g_mounts[i].is_supported = 1;
      }
    } else if (strcmp(m, "uma0:") == 0) {
      if (mcd_on_uma0 ||
          (xmc_idx >= 0 && g_mounts[xmc_idx].is_mounted &&
           g_mounts[i].total_bytes > 0 &&
           g_mounts[i].total_bytes == g_mounts[xmc_idx].total_bytes &&
           g_mounts[i].free_bytes == g_mounts[xmc_idx].free_bytes)) {
        g_mounts[i].is_supported = 0;
        g_mounts[i].is_sony_mc = 1;
        snprintf(g_mounts[i].block_reason, sizeof(g_mounts[i].block_reason),
                 "Sony Memory Card on uma0: (unsupported)");
      } else if (g_mounts[i].total_bytes > 0 &&
                 g_mounts[i].total_bytes <= 1800ULL * 1024ULL * 1024ULL) {
        g_mounts[i].is_supported = 0;
        snprintf(g_mounts[i].block_reason, sizeof(g_mounts[i].block_reason),
                 "Internal memory on uma0: (too small, 4 GB+ required)");
      } else {
        g_mounts[i].is_supported = 1;
      }
    }
  }
}

static void format_size(uint64_t bytes, char *out, size_t out_len) {
  if (bytes >= (1024ULL * 1024ULL * 1024ULL)) {
    unsigned int gb = (unsigned int)(bytes / (1024ULL * 1024ULL * 1024ULL));
    unsigned int frac = (unsigned int)((bytes % (1024ULL * 1024ULL * 1024ULL)) /
                                       (1024ULL * 1024ULL * 100ULL));
    snprintf(out, out_len, "%u.%u GB", gb, frac);
  } else if (bytes >= (1024ULL * 1024ULL)) {
    unsigned int mb = (unsigned int)(bytes / (1024ULL * 1024ULL));
    snprintf(out, out_len, "%u MB", mb);
  } else if (bytes > 0) {
    unsigned int kb = (unsigned int)(bytes / 1024ULL);
    snprintf(out, out_len, "%u KB", kb);
  } else {
    snprintf(out, out_len, "N/A");
  }
}

static void save_mount_preference(const char *mount_name) {
  sceIoMkdir("ur0:data", 0777);
  sceIoMkdir(CONFIG_DIR_UR0, 0777);
  SceUID fd = sceIoOpen(CONFIG_PATH_UR0,
                         SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (fd >= 0) {
    sceIoWrite(fd, mount_name, strlen(mount_name));
    sceIoClose(fd);
  }

  sceIoMkdir("ux0:data", 0777);
  sceIoMkdir(CONFIG_DIR_UX0, 0777);
  fd = sceIoOpen(CONFIG_PATH_UX0, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC,
                 0777);
  if (fd >= 0) {
    sceIoWrite(fd, mount_name, strlen(mount_name));
    sceIoClose(fd);
  }
}

static void load_mount_preference(void) {
  const char *paths[] = {CONFIG_PATH_UR0, CONFIG_PATH_UX0};
  char buf[32];

  for (size_t p = 0; p < sizeof(paths) / sizeof(paths[0]); p++) {
    SceUID fd = sceIoOpen(paths[p], SCE_O_RDONLY, 0);
    if (fd >= 0) {
      memset(buf, 0, sizeof(buf));
      int rd = sceIoRead(fd, buf, sizeof(buf) - 1);
      sceIoClose(fd);
      if (rd > 0) {
        while (rd > 0 && (buf[rd - 1] == '\r' || buf[rd - 1] == '\n' ||
                          buf[rd - 1] == ' ')) {
          buf[--rd] = '\0';
        }
        for (size_t i = 0; i < NUM_MOUNTS; i++) {
          if (strcmp(buf, g_mounts[i].name) == 0 && g_mounts[i].is_supported) {
            g_selected_mount_idx = i;
            return;
          }
        }
      }
    }
  }

  /* Default preference: first supported mounted drive with zImage, else first supported */
  for (size_t i = 0; i < NUM_MOUNTS; i++) {
    if (!g_mounts[i].is_supported) continue;
    char test_path[32];
    snprintf(test_path, sizeof(test_path), "%sandroid/zImage", g_mounts[i].name);
    if (file_exists(test_path)) {
      g_selected_mount_idx = i;
      return;
    }
  }

  for (size_t i = 0; i < NUM_MOUNTS; i++) {
    if (g_mounts[i].is_supported) {
      g_selected_mount_idx = i;
      return;
    }
  }

  g_selected_mount_idx = 0;
}

static int64_t get_file_size(const char *path) {
  SceIoStat st;
  memset(&st, 0, sizeof(st));
  if (sceIoGetstat(path, &st) < 0) return -1;
  return (int64_t)st.st_size;
}

static void write_vpk_version_marker(const char *mount) {
  char path[128];
  snprintf(path, sizeof(path), "%sandroid/.vpk_version", mount);
  SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (fd >= 0) {
    sceIoWrite(fd, CURRENT_APP_VERSION, strlen(CURRENT_APP_VERSION));
    sceIoClose(fd);
  }
}

static void check_mount_files(const char *mount, MountFileStatus *status) {
  char path[128];

  snprintf(path, sizeof(path), "%sandroid/zImage", mount);
  status->kernel_present = file_exists(path);

  snprintf(path, sizeof(path), "%sandroid/vita.dtb", mount);
  status->dtb_present = file_exists(path);
  if (!status->dtb_present) {
    snprintf(path, sizeof(path), "%sandroid/vita1000.dtb", mount);
    status->dtb_present = file_exists(path);
  }
  if (!status->dtb_present) {
    snprintf(path, sizeof(path), "%sandroid/vita2000.dtb", mount);
    status->dtb_present = file_exists(path);
  }
  if (!status->dtb_present) {
    snprintf(path, sizeof(path), "%sandroid/pstv.dtb", mount);
    status->dtb_present = file_exists(path);
  }

  snprintf(path, sizeof(path), "%sandroid/payload.bin", mount);
  status->payload_present = file_exists(path);

  snprintf(path, sizeof(path), "%sandroid/baremetal-loader.skprx", mount);
  status->loader_present = file_exists(path);

  snprintf(path, sizeof(path), "%sandroid/wpa_supplicant.conf", mount);
  status->wifi_present = file_exists(path);

  snprintf(path, sizeof(path), "%sandroid/firmware/venezia/vipimg.bin", mount);
  status->vip_fw_present = (get_file_size(path) >= 0x40000);
  if (!status->vip_fw_present) {
    snprintf(path, sizeof(path), "%slinux/firmware/venezia/vipimg.bin", mount);
    status->vip_fw_present = (get_file_size(path) >= 0x40000);
  }

  snprintf(path, sizeof(path), "%sandroid/system.img", mount);
  status->system_img_present = (get_file_size(path) >= (100LL * 1024LL * 1024LL));

  snprintf(path, sizeof(path), "%sandroid/vendor.img", mount);
  status->vendor_img_present = (get_file_size(path) >= (1LL * 1024LL * 1024LL));

  snprintf(path, sizeof(path), "%sandroid/userdata.img", mount);
  status->userdata_img_present = (get_file_size(path) >= (256LL * 1024LL * 1024LL));

  snprintf(path, sizeof(path), "%sandroid/cache.img", mount);
  status->cache_img_present = (get_file_size(path) >= (16LL * 1024LL * 1024LL));

  snprintf(status->installed_version, sizeof(status->installed_version), "v1.x / legacy");
  snprintf(path, sizeof(path), "%sandroid/.vpk_version", mount);
  SceUID vfd = sceIoOpen(path, SCE_O_RDONLY, 0);
  if (vfd >= 0) {
    char vbuf[32];
    memset(vbuf, 0, sizeof(vbuf));
    int rd = sceIoRead(vfd, vbuf, sizeof(vbuf) - 1);
    sceIoClose(vfd);
    if (rd > 0) {
      while (rd > 0 && (vbuf[rd - 1] == '\r' || vbuf[rd - 1] == '\n' || vbuf[rd - 1] == ' ')) {
        vbuf[--rd] = '\0';
      }
      if (vbuf[0]) {
        snprintf(status->installed_version, sizeof(status->installed_version), "%s", vbuf);
      }
    }
  }

  status->version_mismatch = 0;
  if (status->kernel_present && status->dtb_present &&
      status->payload_present && status->loader_present &&
      file_exists("app0:data/zImage")) {
    char zpath[128];
    snprintf(zpath, sizeof(zpath), "%sandroid/zImage", mount);
    int64_t bundled_sz = get_file_size("app0:data/zImage");
    int64_t inst_sz = get_file_size(zpath);
    if (strcmp(status->installed_version, CURRENT_APP_VERSION) != 0 ||
        (bundled_sz > 0 && inst_sz != bundled_sz)) {
      status->version_mismatch = 1;
    }
  }
}

static int are_keyfiles_present_on_mount(const MountFileStatus *status) {
  return (status->kernel_present && status->dtb_present &&
          status->payload_present && status->loader_present);
}

static unsigned int get_existing_userdata_mb(const char *mount) {
  char ud_path[96];
  snprintf(ud_path, sizeof(ud_path), "%sandroid/userdata.img", mount);
  int64_t sz = get_file_size(ud_path);
  if (sz < (256LL * 1024LL * 1024LL)) {
    return 0U;
  }
  return (unsigned int)((uint64_t)sz / (1024ULL * 1024ULL));
}

static uint64_t compute_required_space_bytes(const char *mount) {
  MountFileStatus st;
  memset(&st, 0, sizeof(st));
  check_mount_files(mount, &st);

  uint64_t req = 0;
  if (!are_keyfiles_present_on_mount(&st)) {
    req += 32ULL * 1024ULL * 1024ULL;
  }
  if (!st.system_img_present) {
    req += 550ULL * 1024ULL * 1024ULL;
  }
  if (!st.vendor_img_present) {
    req += 16ULL * 1024ULL * 1024ULL;
  }
  if (!st.userdata_img_present) {
    req += (uint64_t)kUserdataSizesMb[g_userdata_size_idx] * 1024ULL * 1024ULL;
  } else {
    unsigned int cur_mb = get_existing_userdata_mb(mount);
    unsigned int target_mb = kUserdataSizesMb[g_userdata_size_idx];
    if (cur_mb > 0U && target_mb > cur_mb + 16U) {
      req += (uint64_t)(target_mb - cur_mb) * 1024ULL * 1024ULL;
    }
  }
  if (!st.cache_img_present) {
    req += 64ULL * 1024ULL * 1024ULL;
  }
  if (st.system_img_present && st.vendor_img_present &&
      st.userdata_img_present && st.cache_img_present) {
    req += 128ULL * 1024ULL * 1024ULL;
  } else {
    req += 256ULL * 1024ULL * 1024ULL;
  }
  return req;
}

static int find_mount_index(const char *mount) {
  for (size_t i = 0; i < NUM_MOUNTS; i++) {
    if (strcmp(g_mounts[i].name, mount) == 0) {
      return (int)i;
    }
  }
  return -1;
}

static int check_storage_ready_or_modal(int mount_idx, int require_os_images) {
  if (mount_idx < 0 || mount_idx >= (int)NUM_MOUNTS) {
    return 0;
  }

  refresh_mounts();
  const MountEntry *me = &g_mounts[mount_idx];
  if (!me->is_mounted) {
    gui_draw_progress_modal("STORAGE NOT MOUNTED", me->name, 0.0f,
                            "Mount a supported SD2Vita partition first.",
                            "TAP SCREEN OR PRESS CROSS TO RETURN");
    sceKernelDelayThread(400 * 1000);
    gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
    return 0;
  }

  if (!me->is_supported) {
    gui_draw_progress_modal("UNSUPPORTED STORAGE",
                            me->block_reason[0] ? me->block_reason : me->name, 0.0f,
                            "Install to SD2Vita (ux0: or uma0:) with 4 GB+ free instead.",
                            "TAP SCREEN OR PRESS CROSS TO RETURN");
    sceKernelDelayThread(400 * 1000);
    gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
    return 0;
  }

  uint64_t req_bytes = compute_required_space_bytes(me->name);
  if (me->total_bytes > 0 && me->free_bytes < req_bytes) {
    char req_str[16], free_str[16], msg[128];
    format_size(req_bytes, req_str, sizeof(req_str));
    format_size(me->free_bytes, free_str, sizeof(free_str));
    snprintf(msg, sizeof(msg), "Need %s free, only %s available on %s.",
             req_str, free_str, me->name);
    gui_draw_progress_modal("INSUFFICIENT FREE SPACE", msg, 0.0f,
                            "Free up space on SD2Vita (4 GB+ needed for first boot).",
                            "TAP SCREEN OR PRESS CROSS TO RETURN");
    sceKernelDelayThread(400 * 1000);
    gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
    return 0;
  }

  if (require_os_images) {
    MountFileStatus st;
    memset(&st, 0, sizeof(st));
    check_mount_files(me->name, &st);
    if (!st.system_img_present || !st.vendor_img_present) {
      gui_draw_progress_modal("ANDROID OS IMAGES MISSING", me->name, 0.0f,
                              "Download OS (~510 MB) or copy system.img + vendor.img first.",
                              "TAP SCREEN OR PRESS CROSS TO RETURN");
      sceKernelDelayThread(400 * 1000);
      gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
      return 0;
    }
  }

  return 1;
}

static int are_bundled_files_present(void) {
  return file_exists("app0:data/zImage") &&
         file_exists("app0:data/baremetal-loader.skprx") &&
         file_exists("app0:data/payload.bin");
}

static inline uint32_t wait_button_press(uint32_t mask) {
  return gui_wait_button_press(mask);
}

static inline void draw_progress_modal(const char *title, const char *cur_file, float progress, const char *status_str, const char *badge_prompt) {
  gui_draw_progress_modal(title, cur_file, progress, status_str, badge_prompt);
}

static void mount_partition_interactive(const char *mount) {
  draw_progress_modal("MOUNTING STORAGE PARTITION", mount, 0.5f, "Requesting VitaOS to mount storage...", NULL);
  sceKernelDelayThread(200 * 1000);

  int res = mount_partition(mount);
  if (res >= 0) {
    draw_progress_modal("PARTITION MOUNTED", mount, 1.0f, "[OK] Storage partition successfully mounted!", NULL);
    sceKernelDelayThread(600 * 1000);
    refresh_mounts();
  } else {
    draw_progress_modal("MOUNT FAILED", mount, 0.0f, "Could not mount partition. Ensure storage is inserted.", "TAP SCREEN OR PRESS CROSS TO RETURN");
    sceKernelDelayThread(400 * 1000);
    wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_START | SCE_CTRL_CIRCLE);
  }
}

static int copy_file(const char *src_path, const char *dst_path, int overwrite) {
  if (!overwrite && file_exists(dst_path)) {
    return 0;
  }

  SceUID src_fd = sceIoOpen(src_path, SCE_O_RDONLY, 0);
  if (src_fd < 0) {
    return src_fd;
  }

  SceUID dst_fd = sceIoOpen(dst_path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (dst_fd < 0) {
    sceIoClose(src_fd);
    return dst_fd;
  }

  static char buffer[128 * 1024];
  int read_bytes;

  while ((read_bytes = sceIoRead(src_fd, buffer, sizeof(buffer))) > 0) {
    int written = sceIoWrite(dst_fd, buffer, read_bytes);
    if (written != read_bytes) {
      sceIoClose(src_fd);
      sceIoClose(dst_fd);
      return -1;
    }
  }

  sceIoClose(src_fd);
  sceIoClose(dst_fd);

  if (read_bytes < 0) {
    return read_bytes;
  }

  return 0;
}

static void detect_console_hardware(char *model_out, size_t model_len,
                                    char *dtb_out, size_t dtb_len,
                                    char *fw_out, size_t fw_len,
                                    int *fw_ok) {
  SceKernelFwInfo fw;
  memset(&fw, 0, sizeof(fw));
  fw.size = sizeof(fw);
  if (_vshSblGetSystemSwVersion(&fw) >= 0) {
    snprintf(fw_out, fw_len, "%s", fw.versionString);
    *fw_ok = (strstr(fw.versionString, "3.60") != NULL ||
              strstr(fw.versionString, "3.65") != NULL ||
              fw.version == 0x03600000 || fw.version == 0x03650000);
  } else {
    snprintf(fw_out, fw_len, "Unknown");
    *fw_ok = 0;
  }

  int is_dolce = vshSblAimgrIsDolce();
  int is_mc_emu = vshSysconIsMCEmuCapable();
  int has_wwan = vshSysconHasWWAN();

  if (is_dolce) {
    snprintf(model_out, model_len, "PlayStation TV (VTE-1000)");
    snprintf(dtb_out, dtb_len, "pstv.dtb");
  } else if (is_mc_emu) {
    snprintf(model_out, model_len, "PS Vita 2000 (Slim LCD)");
    snprintf(dtb_out, dtb_len, "vita2000.dtb");
  } else {
    snprintf(model_out, model_len,
             has_wwan ? "PS Vita 1000 (3G/Wi-Fi OLED)" : "PS Vita 1000 (Wi-Fi OLED)");
    snprintf(dtb_out, dtb_len, "vita1000.dtb");
  }
}

static void draw_wizard_chrome(int step, const char *subtitle, int show_dash_btn, const GuiRect *r_dash) {
  static const char *const step_labels[4] = {"Hardware", "Storage", "Install", "Finish"};

  gui_clear_screen();

  /* M3 Top App Bar */
  gui_draw_rect(0, 0, SCREEN_W, 64, MD3_DARK_SURFACE_CONTAINER_LOW);
  gui_draw_rect(0, 64, SCREEN_W, 1, MD3_DARK_OUTLINE_VARIANT);
  gui_draw_rounded_rect(20, 18, 6, 28, 3, MD3_DARK_PRIMARY);
  gui_draw_md3_text(36, 9, "AndroidOnVita Setup", MD3_DARK_ON_SURFACE, MD3_FONT_TITLE_LG);
  int title_w = gui_measure_md3_text(MD3_FONT_TITLE_LG, "AndroidOnVita Setup");
  gui_draw_md3_chip(36 + title_w + 12, 13, CURRENT_APP_VERSION, MD3_DARK_PRIMARY_CONTAINER, MD3_DARK_ON_PRIMARY_CONTAINER, MD3_RGBA(0, 0, 0, 0));

  char sub_buf[128];
  snprintf(sub_buf, sizeof(sub_buf), "Step %d of 4 - %s", step + 1, subtitle ? subtitle : "");
  gui_draw_md3_text(36, 41, sub_buf, MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);

  if (show_dash_btn && r_dash) {
    gui_draw_md3_button(r_dash, "Dashboard", NULL, "START", MD3_BTN_COMPACT_TONAL, 0);
  }

  gui_draw_md3_stepper(76, step_labels, 4, step);
}

static void wait_ctrl_release(void) {
  SceCtrlData pad;
  GuiTouchState ts;
  memset(&ts, 0, sizeof(ts));
  while (1) {
    sceCtrlPeekBufferPositive(0, &pad, 1);
    gui_touch_poll(&ts);
    if (!pad.buttons && !ts.is_down) break;
    gui_wait_vblank();
  }
}

typedef enum {
  WIZ_FSTATE_PENDING = 0,
  WIZ_FSTATE_WRITING,
  WIZ_FSTATE_DONE,
  WIZ_FSTATE_KEPT,
  WIZ_FSTATE_SKIPPED,
  WIZ_FSTATE_ERROR
} WizFileState;

/*
 * Ensures <mount>android/firmware/venezia/vipimg.bin is present by reusing a
 * dual-boot LinuxOnVita copy when available or decrypting os0:kd/vipimg.skprx
 * on-device with fw-extractor.skprx.
 * Returns: 1 = already present, 0 = newly extracted/copied, -1 = skipped/failed.
 */
static int extract_vip_firmware(const char *mount) {
  char dst_vip[160];
  snprintf(dst_vip, sizeof(dst_vip), "%sandroid/firmware/venezia/vipimg.bin", mount);
  if (get_file_size(dst_vip) >= 0x40000) {
    return 1;
  }

  char dir[128];
  snprintf(dir, sizeof(dir), "%sandroid", mount);
  sceIoMkdir(dir, 0777);
  snprintf(dir, sizeof(dir), "%sandroid/firmware", mount);
  sceIoMkdir(dir, 0777);
  snprintf(dir, sizeof(dir), "%sandroid/firmware/venezia", mount);
  sceIoMkdir(dir, 0777);

  char linux_vip[160];
  snprintf(linux_vip, sizeof(linux_vip), "%slinux/firmware/venezia/vipimg.bin", mount);
  if (get_file_size(linux_vip) >= 0x40000) {
    if (copy_file(linux_vip, dst_vip, 1) == 0 && get_file_size(dst_vip) >= 0x40000) {
      sceIoSync(mount, 0);
      return 0;
    }
  }

  if (!file_exists("app0:data/fw-extractor.skprx")) {
    return -1;
  }

  char tmp_skprx[160];
  snprintf(tmp_skprx, sizeof(tmp_skprx), "%sandroid/.fw-extractor.skprx", mount);
  if (copy_file("app0:data/fw-extractor.skprx", tmp_skprx, 1) != 0) {
    return -1;
  }

  taiLoadStartKernelModule(tmp_skprx, strlen(mount) + 1, (void *)mount, 0);
  sceIoRemove(tmp_skprx);
  sceIoSync(mount, 0);

  if (get_file_size(dst_vip) >= 0x40000) {
    return 0;
  }
  return -1;
}

static void draw_wizard_install_step(const char *mount, int cur_idx, int total, float progress,
                                     const char *cur_label, const WizFileState *states) {
  GuiRect r_dash = {780, 14, 160, 36};
  draw_wizard_chrome(2, "Installing Android Files", 0, &r_dash);

  /* Progress Header Card */
  GuiRect r_prog = {24, 136, 912, 86};
  gui_draw_md3_card(&r_prog, MD3_RADIUS_LG, MD3_DARK_SURFACE_CONTAINER, MD3_DARK_OUTLINE_VARIANT, 1);

  char hdr_buf[128];
  snprintf(hdr_buf, sizeof(hdr_buf), "Installing Android 8.1 to %sandroid/", mount);
  gui_draw_md3_text(42, 148, hdr_buf, MD3_DARK_ON_SURFACE, MD3_FONT_TITLE_MD);

  char pct_buf[16];
  int pct = (int)(progress * 100.0f + 0.5f);
  if (pct > 100) pct = 100;
  snprintf(pct_buf, sizeof(pct_buf), "%d%%", pct);
  gui_draw_md3_text_right(918, 148, pct_buf, MD3_DARK_PRIMARY, MD3_FONT_TITLE_MD);

  gui_draw_md3_text_clipped(42, 174, 860, cur_label ? cur_label : "Preparing transfer...", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
  gui_draw_md3_progress_bar(42, 200, 876, 10, progress, MD3_DARK_SURFACE_CONTAINER_LOWEST, MD3_DARK_PRIMARY);

  /* Live File Checklist Card */
  GuiRect r_list = {24, 234, 912, 202};
  gui_draw_md3_card(&r_list, MD3_RADIUS_LG, MD3_DARK_SURFACE_CONTAINER, MD3_DARK_OUTLINE_VARIANT, 1);
  gui_draw_md3_text(42, 246, "ASSET TRANSFER STATUS", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);

  int num_bundle = (int)(sizeof(g_bundle_files) / sizeof(g_bundle_files[0]));
  int cols = 2;
  int rows = (total + 1) / cols;
  for (int i = 0; i < total; i++) {
    int col = i / rows;
    int row = i % rows;
    int cell_x = 42 + col * 448;
    int cell_y = 272 + row * 31;

    const char *item_name = (i < num_bundle) ? g_bundle_files[i].dst_rel : "firmware/venezia/vipimg.bin";
    gui_draw_md3_text_clipped(cell_x, cell_y + 2, 310, item_name, MD3_DARK_ON_SURFACE, MD3_FONT_MONO_SM);

    const char *st_text = "Pending";
    uint32_t st_bg = MD3_DARK_SURFACE_CONTAINER_HIGHEST;
    uint32_t st_fg = MD3_DARK_ON_SURFACE_VARIANT;
    if (states[i] == WIZ_FSTATE_WRITING || i == cur_idx) {
      st_text = "Writing";
      st_bg = MD3_DARK_PRIMARY_CONTAINER;
      st_fg = MD3_DARK_ON_PRIMARY_CONTAINER;
    } else if (states[i] == WIZ_FSTATE_DONE) {
      st_text = "Done";
      st_bg = MD3_DARK_TERTIARY_CONTAINER;
      st_fg = MD3_DARK_ON_TERTIARY_CONTAINER;
    } else if (states[i] == WIZ_FSTATE_KEPT) {
      st_text = "Kept";
      st_bg = MD3_DARK_SECONDARY_CONTAINER;
      st_fg = MD3_DARK_ON_SECONDARY_CONTAINER;
    } else if (states[i] == WIZ_FSTATE_SKIPPED) {
      st_text = "Skipped";
      st_bg = MD3_DARK_WARNING_CONTAINER;
      st_fg = MD3_DARK_ON_WARNING_CONTAINER;
    } else if (states[i] == WIZ_FSTATE_ERROR) {
      st_text = "Error";
      st_bg = MD3_DARK_ERROR_CONTAINER;
      st_fg = MD3_DARK_ON_ERROR_CONTAINER;
    }

    gui_draw_md3_chip_right(cell_x + 428, cell_y, st_text, st_bg, st_fg, MD3_RGBA(0, 0, 0, 0));
  }

  gui_draw_md3_text_centered(SCREEN_W / 2, 478, "Copying Android kernel, device trees, and baremetal loaders. Please do not power off.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
  gui_swap_buffers();
}

/* Returns 1 if user selects Boot Android Now on completion, 0 to return to launcher */
static int run_install_wizard(int is_first_run, int start_step) {
  int step = start_step;
  if (step < 0) step = 0;
  if (step > 2) step = 2;
  int last_copied = 0;
  int last_kept = 0;
  int last_errors = 0;
  int needs_redraw = 1;

  GuiRect r_dash = {780, 14, 160, 36};
  GuiRect r_prev = {24, 452, 232, 70};
  GuiRect r_next = {656, 452, 280, 70};

  char model_str[64], dtb_str[32], fw_str[32];
  int fw_ok = 0;
  detect_console_hardware(model_str, sizeof(model_str), dtb_str, sizeof(dtb_str), fw_str, sizeof(fw_str), &fw_ok);
  int bundled_ok = are_bundled_files_present();

  wait_ctrl_release();

  while (1) {
    if (step == 2) {
      /* Step 3 of 4: Live Asset Installation */
      const char *mount = g_mounts[g_selected_mount_idx].name;
      char linux_dir[64];
      snprintf(linux_dir, sizeof(linux_dir), "%sandroid", mount);
      sceIoMkdir(linux_dir, 0777);

      int num_files = (int)(sizeof(g_bundle_files) / sizeof(g_bundle_files[0]));
      int total_steps = num_files + 1;
      WizFileState states[16];
      for (int i = 0; i < total_steps && i < 16; i++) {
        states[i] = WIZ_FSTATE_PENDING;
      }

      last_copied = 0;
      last_kept = 0;
      last_errors = 0;

      for (int i = 0; i < num_files; i++) {
        char src[256], dst[256], lbl[128];
        snprintf(src, sizeof(src), "app0:data/%s", g_bundle_files[i].src_rel);
        snprintf(dst, sizeof(dst), "%sandroid/%s", mount, g_bundle_files[i].dst_rel);

        if (!g_bundle_files[i].overwrite_if_exists && file_exists(dst)) {
          states[i] = WIZ_FSTATE_KEPT;
          last_kept++;
          snprintf(lbl, sizeof(lbl), "Preserved existing %s", g_bundle_files[i].dst_rel);
          draw_wizard_install_step(mount, -1, total_steps, (float)(i + 1) / (float)total_steps, lbl, states);
          sceKernelDelayThread(80 * 1000);
          continue;
        }

        states[i] = WIZ_FSTATE_WRITING;
        snprintf(lbl, sizeof(lbl), "Writing %s (%d of %d)...", g_bundle_files[i].dst_rel, i + 1, total_steps);
        draw_wizard_install_step(mount, i, total_steps, (float)i / (float)total_steps, lbl, states);

        int res = copy_file(src, dst, g_bundle_files[i].overwrite_if_exists);
        if (res == 0) {
          states[i] = WIZ_FSTATE_DONE;
          last_copied++;
        } else {
          states[i] = WIZ_FSTATE_ERROR;
          if (g_bundle_files[i].is_mandatory) {
            last_errors++;
          }
        }
        draw_wizard_install_step(mount, -1, total_steps, (float)(i + 1) / (float)total_steps, lbl, states);
      }

      /* Final non-fatal step: extract console's own Venezia H.264 firmware */
      if (num_files < 16) {
        states[num_files] = WIZ_FSTATE_WRITING;
        draw_wizard_install_step(mount, num_files, total_steps,
                                 (float)num_files / (float)total_steps,
                                 "Extracting video codec firmware (vipimg.bin)...", states);
        int fw_rc = extract_vip_firmware(mount);
        if (fw_rc == 1) {
          states[num_files] = WIZ_FSTATE_KEPT;
          last_kept++;
        } else if (fw_rc == 0) {
          states[num_files] = WIZ_FSTATE_DONE;
          last_copied++;
        } else {
          states[num_files] = WIZ_FSTATE_SKIPPED;
        }
        draw_wizard_install_step(mount, -1, total_steps, 1.0f,
                                 fw_rc >= 0 ? "Video codec firmware ready" :
                                              "Video codec firmware skipped (software decode active)",
                                 states);
      }

      /* Sync loaders to ux0: for fallback compatibility */
      if (strcmp(mount, "ux0:") != 0 && dir_exists("ux0:")) {
        sceIoMkdir("ux0:android", 0777);
        copy_file("app0:data/baremetal-loader.skprx", "ux0:android/baremetal-loader.skprx", 1);
        copy_file("app0:data/baremetal-loader_360.skprx", "ux0:android/baremetal-loader_360.skprx", 1);
        copy_file("app0:data/payload.bin", "ux0:android/payload.bin", 1);
      }

      if (last_errors == 0) {
        extract_vip_firmware(mount);
  write_vpk_version_marker(mount);
      }

      sceIoSync("ux0:", 0);
      sceIoSync("ur0:", 0);
      sceKernelDelayThread(350 * 1000);

      step = 3;
      needs_redraw = 1;
      wait_ctrl_release();
      continue;
    }

    if (needs_redraw) {
      if (step == 0) {
        draw_wizard_chrome(0, "Hardware & Environment Check", 1, &r_dash);

        GuiRect r_left = {24, 136, 444, 300};
        gui_draw_md3_card(&r_left, MD3_RADIUS_LG, MD3_DARK_SURFACE_CONTAINER, MD3_DARK_OUTLINE_VARIANT, 1);
        gui_draw_md3_text(44, 154, is_first_run ? "Welcome to AndroidOnVita" : "Guided Setup Wizard", MD3_DARK_ON_SURFACE, MD3_FONT_TITLE_MD);
        gui_draw_md3_text(44, 186, "This setup copies the Android 8.1 kernel, calibrated", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
        gui_draw_md3_text(44, 208, "device trees, and baremetal bootloader to storage.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);

        GuiRect r_note = {44, 244, 404, 84};
        gui_draw_md3_card(&r_note, MD3_RADIUS_MD, MD3_DARK_SURFACE_CONTAINER_HIGH, MD3_DARK_OUTLINE_VARIANT, 1);
        gui_draw_md3_text(60, 256, "Non-Destructive Installation", MD3_DARK_PRIMARY, MD3_FONT_LABEL_LG);
        gui_draw_md3_text(60, 280, "Your PS Vita firmware, games, saves, and plugins", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
        gui_draw_md3_text(60, 300, "remain completely untouched on VitaOS.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);

        gui_draw_md3_text(44, 348, "1. Verify console hardware and bundled assets", MD3_DARK_ON_SURFACE, MD3_FONT_BODY_MD);
        gui_draw_md3_text(44, 372, "2. Choose SD2Vita storage (4.0 GB+ free required)", MD3_DARK_ON_SURFACE, MD3_FONT_BODY_MD);
        gui_draw_md3_text(44, 396, "3. Install files and download Android OS (~510 MB)", MD3_DARK_ON_SURFACE, MD3_FONT_BODY_MD);

        GuiRect r_right = {484, 136, 452, 300};
        gui_draw_md3_card(&r_right, MD3_RADIUS_LG, MD3_DARK_SURFACE_CONTAINER, MD3_DARK_OUTLINE_VARIANT, 1);
        gui_draw_md3_text(504, 154, "SYSTEM VERIFICATION", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);

        struct {
          const char *title;
          const char *value;
          const char *chip;
          uint32_t bg;
          uint32_t fg;
        } hw_rows[4] = {
          {"Console Model", model_str, "Verified", MD3_DARK_TERTIARY_CONTAINER, MD3_DARK_ON_TERTIARY_CONTAINER},
          {"System Firmware", fw_str, fw_ok ? "Supported" : "Check",
            fw_ok ? MD3_DARK_TERTIARY_CONTAINER : MD3_DARK_WARNING_CONTAINER,
            fw_ok ? MD3_DARK_ON_TERTIARY_CONTAINER : MD3_DARK_ON_WARNING_CONTAINER},
          {"Device Tree Match", dtb_str, "Matched", MD3_DARK_PRIMARY_CONTAINER, MD3_DARK_ON_PRIMARY_CONTAINER},
          {"Bundled Android Kernel", bundled_ok ? "Kernel & Loaders Ready" : "Missing in app0:data/",
            bundled_ok ? "Ready" : "Missing",
            bundled_ok ? MD3_DARK_TERTIARY_CONTAINER : MD3_DARK_ERROR_CONTAINER,
            bundled_ok ? MD3_DARK_ON_TERTIARY_CONTAINER : MD3_DARK_ON_ERROR_CONTAINER}
        };

        for (int r = 0; r < 4; r++) {
          int ry = 184 + r * 60;
          gui_draw_md3_text(504, ry, hw_rows[r].title, MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
          gui_draw_md3_text_clipped(504, ry + 18, 300, hw_rows[r].value, MD3_DARK_ON_SURFACE, MD3_FONT_BODY_MD);
          gui_draw_md3_chip_right(916, ry + 8, hw_rows[r].chip, hw_rows[r].bg, hw_rows[r].fg, MD3_RGBA(0, 0, 0, 0));
          if (r < 3) {
            gui_draw_rect(504, ry + 48, 412, 1, MD3_DARK_OUTLINE_VARIANT);
          }
        }

        gui_draw_md3_button(&r_prev, "Open Launcher", "Skip to dashboard", "O", MD3_BTN_OUTLINED, 0);
        gui_draw_md3_button(&r_next, "Continue", "Select storage target", "X",
                            bundled_ok ? MD3_BTN_FILLED_PRIMARY : MD3_BTN_TONAL, 0);
      } else if (step == 1) {
        draw_wizard_chrome(1, "Choose Installation Storage", 1, &r_dash);

        int card_h = 54, card_gap = 6;
        for (size_t i = 0; i < NUM_MOUNTS; i++) {
          int is_sel = ((int)i == g_selected_mount_idx);
          GuiRect r_card = {24, 136 + (int)i * (card_h + card_gap), 520, card_h};
          uint32_t bg = is_sel ? MD3_DARK_SURFACE_CONTAINER_HIGH : MD3_DARK_SURFACE_CONTAINER;
          uint32_t bdr = is_sel ? MD3_DARK_PRIMARY : MD3_DARK_OUTLINE_VARIANT;
          gui_draw_md3_card(&r_card, MD3_RADIUS_LG, bg, bdr, is_sel ? 2 : 1);
          if (is_sel) {
            gui_draw_rounded_rect(r_card.x + 6, r_card.y + 10, 4, r_card.h - 20, 2, MD3_DARK_PRIMARY);
          }

          int text_x = r_card.x + (is_sel ? 18 : 14);
          char tbuf[64];
          snprintf(tbuf, sizeof(tbuf), "%s (%s)", g_mounts[i].name, g_mounts[i].label);
          int right_x = r_card.x + r_card.w - 12;
          if (g_mounts[i].is_mounted) {
            uint64_t card_req = compute_required_space_bytes(g_mounts[i].name);
            if (!g_mounts[i].is_supported) {
              int cw = gui_draw_md3_chip_right(right_x, r_card.y + 8, "Unsupported", MD3_DARK_ERROR_CONTAINER, MD3_DARK_ON_ERROR_CONTAINER, MD3_RGBA(0, 0, 0, 0));
              right_x -= (cw + 6);
            } else if (g_mounts[i].total_bytes > 0 && g_mounts[i].free_bytes < card_req) {
              int cw = gui_draw_md3_chip_right(right_x, r_card.y + 8, "Low Space", MD3_DARK_WARNING_CONTAINER, MD3_DARK_ON_WARNING_CONTAINER, MD3_RGBA(0, 0, 0, 0));
              right_x -= (cw + 6);
            } else {
              int cw = gui_draw_md3_chip_right(right_x, r_card.y + 8, "Mounted", MD3_DARK_TERTIARY_CONTAINER, MD3_DARK_ON_TERTIARY_CONTAINER, MD3_RGBA(0, 0, 0, 0));
              right_x -= (cw + 6);
            }
          } else {
            int cw = gui_draw_md3_chip_right(right_x, r_card.y + 8, "Unmounted", MD3_DARK_SURFACE_CONTAINER_HIGHEST, MD3_DARK_ON_SURFACE_VARIANT, MD3_RGBA(0, 0, 0, 0));
            right_x -= (cw + 6);
          }
          if (strcmp(g_mounts[i].name, "ux0:") == 0 && g_mounts[i].is_supported) {
            int cw = gui_draw_md3_chip_right(right_x, r_card.y + 8, "Recommended", MD3_DARK_PRIMARY_CONTAINER, MD3_DARK_ON_PRIMARY_CONTAINER, MD3_RGBA(0, 0, 0, 0));
            right_x -= (cw + 6);
          }
          gui_draw_md3_text_clipped(text_x, r_card.y + 8, right_x - text_x - 6, tbuf,
                                    is_sel ? MD3_DARK_PRIMARY : MD3_DARK_ON_SURFACE, MD3_FONT_LABEL_LG);

          if (g_mounts[i].is_mounted) {
            if (!g_mounts[i].is_supported && g_mounts[i].block_reason[0]) {
              gui_draw_md3_text_clipped(text_x, r_card.y + 30, r_card.w - 30, g_mounts[i].block_reason, MD3_DARK_ERROR, MD3_FONT_LABEL_SM);
            } else {
              char tot[16], fre[16], sub[64];
              format_size(g_mounts[i].total_bytes, tot, sizeof(tot));
              format_size(g_mounts[i].free_bytes, fre, sizeof(fre));
              snprintf(sub, sizeof(sub), "%s free of %s", fre, tot);
              gui_draw_md3_text(text_x, r_card.y + 30, sub, MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
            }
          } else {
            gui_draw_md3_text(text_x, r_card.y + 30, "Not mounted - tap Mount Drive below", MD3_DARK_OUTLINE, MD3_FONT_LABEL_SM);
          }
        }

        GuiRect r_info = {560, 136, 376, 300};
        gui_draw_md3_card(&r_info, MD3_RADIUS_LG, MD3_DARK_SURFACE_CONTAINER, MD3_DARK_OUTLINE_VARIANT, 1);
        gui_draw_md3_text(580, 152, "TARGET DETAILS", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);

        const char *mname = g_mounts[g_selected_mount_idx].name;
        int is_mnt = g_mounts[g_selected_mount_idx].is_mounted;
        int is_sup = g_mounts[g_selected_mount_idx].is_supported;
        uint64_t req_bytes = compute_required_space_bytes(mname);
        int low_space = (is_mnt && g_mounts[g_selected_mount_idx].total_bytes > 0 &&
                         g_mounts[g_selected_mount_idx].free_bytes < req_bytes);
        char dst_path[64], free_buf[16], req_buf[16], req_label[48];
        snprintf(dst_path, sizeof(dst_path), "%sandroid/", mname);
        format_size(g_mounts[g_selected_mount_idx].free_bytes, free_buf, sizeof(free_buf));
        format_size(req_bytes, req_buf, sizeof(req_buf));
        snprintf(req_label, sizeof(req_label), "%s (%u GB data)", req_buf,
                 kUserdataSizesMb[g_userdata_size_idx] / 1024U);

        gui_draw_md3_text(580, 174, "Destination Path", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
        gui_draw_md3_text(580, 192, dst_path, MD3_DARK_PRIMARY, MD3_FONT_MONO_SM);

        gui_draw_md3_text(580, 214, "Data Size (L/R or Tap)", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
        for (int ci = 0; ci < NUM_USERDATA_SIZES; ci++) {
          int sel = (ci == g_userdata_size_idx);
          GuiRect r_sz = {580 + ci * 68, 232, 62, 28};
          gui_draw_md3_card(&r_sz, MD3_RADIUS_SM,
                            sel ? MD3_DARK_PRIMARY_CONTAINER : MD3_DARK_SURFACE_CONTAINER_HIGH,
                            sel ? MD3_DARK_PRIMARY : MD3_DARK_OUTLINE_VARIANT,
                            sel ? 2 : 1);
          gui_draw_md3_text(r_sz.x + 21, r_sz.y + 6, kUserdataLabels[ci],
                            sel ? MD3_DARK_ON_PRIMARY_CONTAINER : MD3_DARK_ON_SURFACE,
                            MD3_FONT_LABEL_SM);
        }

        gui_draw_md3_text(580, 268, "Required Free", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
        gui_draw_md3_text(580, 286, req_label, MD3_DARK_ON_SURFACE, MD3_FONT_LABEL_SM);

        gui_draw_md3_text(764, 268, "Available Free", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
        gui_draw_md3_text(764, 286, is_mnt ? free_buf : "Unmounted",
                          (!is_mnt || low_space) ? MD3_DARK_WARNING : (is_sup ? MD3_DARK_TERTIARY : MD3_DARK_ERROR),
                          MD3_FONT_LABEL_SM);

        GuiRect r_tip = {580, 314, 336, 108};
        gui_draw_md3_card(&r_tip, MD3_RADIUS_MD,
                          !is_mnt ? MD3_DARK_WARNING_CONTAINER :
                          (!is_sup ? MD3_DARK_ERROR_CONTAINER :
                          (low_space ? MD3_DARK_WARNING_CONTAINER : MD3_DARK_SURFACE_CONTAINER_HIGH)),
                          MD3_RGBA(0, 0, 0, 0), 0);
        if (!is_mnt) {
          gui_draw_md3_text(594, 326, "Drive Not Mounted", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_LABEL_LG);
          gui_draw_md3_text(594, 350, "Select Mount Drive below to mount", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_LABEL_SM);
          gui_draw_md3_text(594, 370, "this partition before installing.", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_LABEL_SM);
        } else if (!is_sup) {
          gui_draw_md3_text(594, 326, "Unsupported Storage", MD3_DARK_ON_ERROR_CONTAINER, MD3_FONT_LABEL_LG);
          gui_draw_md3_text_clipped(594, 350, 308, g_mounts[g_selected_mount_idx].block_reason, MD3_DARK_ON_ERROR_CONTAINER, MD3_FONT_LABEL_SM);
          gui_draw_md3_text(594, 370, "Use SD2Vita (ux0: or uma0:) instead.", MD3_DARK_ON_ERROR_CONTAINER, MD3_FONT_LABEL_SM);
        } else if (low_space) {
          gui_draw_md3_text(594, 326, "Insufficient Free Space", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_LABEL_LG);
          gui_draw_md3_text(594, 350, "Free up space on SD2Vita or choose", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_LABEL_SM);
          gui_draw_md3_text(594, 370, "a smaller Data Size above.", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_LABEL_SM);
        } else if (kUserdataSizesMb[g_userdata_size_idx] >= 4096U) {
          gui_draw_md3_text(594, 326, "Storage Ready (4 GB+ Data)", MD3_DARK_PRIMARY, MD3_FONT_LABEL_LG);
          gui_draw_md3_text(594, 350, "Requires exFAT SD2Vita (default).", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
          gui_draw_md3_text(594, 370, "FAT32 auto-clamps to 3.75 GB.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
        } else {
          gui_draw_md3_text(594, 326, "Storage Ready", MD3_DARK_PRIMARY, MD3_FONT_LABEL_LG);
          gui_draw_md3_text(594, 350, "SD2Vita has enough space for Android.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
          gui_draw_md3_text(594, 370, "Existing wpa_supplicant.conf is kept.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
        }

        gui_draw_md3_button(&r_prev, "Back", "Hardware check", "O", MD3_BTN_TONAL, 0);
        if (!is_mnt) {
          gui_draw_md3_button(&r_next, "Mount Drive", "Mount selected storage", "X", MD3_BTN_FILLED_WARNING, 0);
        } else if (!is_sup) {
          gui_draw_md3_button(&r_next, "Unsupported", "Choose SD2Vita drive", "X", MD3_BTN_TONAL, 0);
        } else if (low_space) {
          gui_draw_md3_button(&r_next, "Low Space", "Need more free space", "X", MD3_BTN_FILLED_WARNING, 0);
        } else {
          gui_draw_md3_button(&r_next, "Install Here", "Begin copying files", "X", MD3_BTN_FILLED_PRIMARY, 0);
        }
      } else if (step == 3) {
        draw_wizard_chrome(3, "Installation Complete", 1, &r_dash);

        const char *mname = g_mounts[g_selected_mount_idx].name;
        MountFileStatus st;
        memset(&st, 0, sizeof(st));
        check_mount_files(mname, &st);
        int ready = (last_errors == 0 && are_keyfiles_present_on_mount(&st));
        int has_os = (st.system_img_present && st.vendor_img_present);
        uint64_t req_done = compute_required_space_bytes(mname);
        int has_space = !(g_mounts[g_selected_mount_idx].total_bytes > 0 &&
                          g_mounts[g_selected_mount_idx].free_bytes < req_done);

        GuiRect r_banner = {24, 136, 912, 82};
        if (ready) {
          gui_draw_md3_card(&r_banner, MD3_RADIUS_LG, MD3_DARK_TERTIARY_CONTAINER, MD3_RGBA(0, 0, 0, 0), 0);
          gui_draw_icon_status(58, 177, MD3_ICON_CHECK, MD3_DARK_TERTIARY, MD3_DARK_ON_TERTIARY);
          gui_draw_md3_text(86, 152, "Installation complete", MD3_DARK_ON_TERTIARY_CONTAINER, MD3_FONT_TITLE_LG);
          char msg[128];
          snprintf(msg, sizeof(msg), "Installed %d files (%d preserved) to %sandroid/ and verified boot assets.", last_copied, last_kept, mname);
          gui_draw_md3_text(86, 186, msg, MD3_DARK_ON_TERTIARY_CONTAINER, MD3_FONT_BODY_MD);
        } else {
          gui_draw_md3_card(&r_banner, MD3_RADIUS_LG, MD3_DARK_ERROR_CONTAINER, MD3_RGBA(0, 0, 0, 0), 0);
          gui_draw_icon_status(58, 177, MD3_ICON_ERROR, MD3_DARK_ERROR, MD3_DARK_ON_ERROR);
          gui_draw_md3_text(86, 152, "Installation finished with errors", MD3_DARK_ON_ERROR_CONTAINER, MD3_FONT_TITLE_LG);
          gui_draw_md3_text(86, 186, "Some mandatory boot files could not be written. Check free space and retry.", MD3_DARK_ON_ERROR_CONTAINER, MD3_FONT_BODY_MD);
        }

        GuiRect r_sum = {24, 230, 912, 206};
        gui_draw_md3_card(&r_sum, MD3_RADIUS_LG, MD3_DARK_SURFACE_CONTAINER, MD3_DARK_OUTLINE_VARIANT, 1);
        gui_draw_md3_text(44, 246, "INSTALLATION SUMMARY & NEXT STEPS", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);

        char dst_buf[64];
        snprintf(dst_buf, sizeof(dst_buf), "%sandroid/", mname);
        gui_draw_md3_text(44, 274, "Target Path:", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
        gui_draw_md3_text(170, 274, dst_buf, MD3_DARK_PRIMARY, MD3_FONT_MONO_SM);

        gui_draw_md3_text(44, 298, "Boot Assets:", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
        gui_draw_md3_text(170, 298, ready ? "zImage, DTBs, payload.bin, and loader.skprx verified" : "Missing required assets",
                          ready ? MD3_DARK_TERTIARY : MD3_DARK_ERROR, MD3_FONT_BODY_MD);

        gui_draw_md3_text(44, 322, "Wi-Fi Config:", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
        gui_draw_md3_text(170, 322, last_kept > 0 ? "Existing wpa_supplicant.conf preserved" : "Template wpa_supplicant.conf created (configure in Android)",
                          MD3_DARK_ON_SURFACE, MD3_FONT_BODY_MD);

        gui_draw_rect(44, 354, 872, 1, MD3_DARK_OUTLINE_VARIANT);
        if (ready && !has_os) {
          gui_draw_md3_text(44, 368, "Press X (Download OS) to fetch system.img + vendor.img (~510 MB) over Wi-Fi.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
          gui_draw_md3_text(44, 392, "Or copy system.img and vendor.img manually into ux0:android/ from your PC.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
        } else if (ready && !has_space) {
          char low_msg[96];
          snprintf(low_msg, sizeof(low_msg),
                   "Not enough free space remains on this card to create %u GB userdata.img.",
                   kUserdataSizesMb[g_userdata_size_idx] / 1024U);
          gui_draw_md3_text(44, 368, low_msg, MD3_DARK_WARNING, MD3_FONT_BODY_MD);
          gui_draw_md3_text(44, 392, "Free up space on your SD2Vita before booting Android.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
        } else {
          gui_draw_md3_text(44, 368, "Press X (Boot Android Now) to launch Android 8.1 immediately, or O to open dashboard.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
          gui_draw_md3_text(44, 392, "First boot creates userdata.img (1-2 min). Wait 1-2 min at Setup Wizard.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
        }

        gui_draw_md3_button(&r_prev, "Back to Launcher", "Open dashboard", "O", MD3_BTN_TONAL, 0);
        if (ready && has_os && has_space) {
          gui_draw_md3_button(&r_next, "Boot Android Now", "Launch Android 8.1", "X", MD3_BTN_FILLED_PRIMARY, 0);
        } else if (ready && !has_os) {
          gui_draw_md3_button(&r_next, "Download OS", "Fetch system + vendor ~510 MB", "X", MD3_BTN_FILLED_WARNING, 0);
        } else {
          gui_draw_md3_button(&r_next, "Retry Install", "Choose another drive", "X", MD3_BTN_FILLED_WARNING, 0);
        }
      }

      gui_swap_buffers();
      needs_redraw = 0;
    } else {
      gui_wait_vblank();
    }

    GuiTouchState ts;
    gui_touch_poll(&ts);

    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlPeekBufferPositive(0, &pad, 1);

    if (ts.just_pressed) {
      if (gui_hit_test(&r_dash, ts.x, ts.y)) {
        return 0;
      }
      if (step == 1) {
        int card_h = 54, card_gap = 6;
        for (size_t i = 0; i < NUM_MOUNTS; i++) {
          GuiRect r_card = {24, 136 + (int)i * (card_h + card_gap), 520, card_h};
          if (gui_hit_test(&r_card, ts.x, ts.y)) {
            g_selected_mount_idx = (int)i;
            sync_userdata_size_from_mount(g_mounts[g_selected_mount_idx].name);
            needs_redraw = 1;
            break;
          }
        }
        for (int ci = 0; ci < NUM_USERDATA_SIZES; ci++) {
          GuiRect r_sz = {580 + ci * 68, 232, 62, 28};
          if (gui_hit_test(&r_sz, ts.x, ts.y)) {
            set_userdata_size_idx(g_mounts[g_selected_mount_idx].name, ci);
            needs_redraw = 1;
            break;
          }
        }
      }
      if (gui_hit_test(&r_prev, ts.x, ts.y)) {
        if (step == 0 || step == 3) return 0;
        if (step == 1) {
          step = 0;
          needs_redraw = 1;
        }
      } else if (gui_hit_test(&r_next, ts.x, ts.y)) {
        if (step == 0) {
          if (bundled_ok) {
            refresh_mounts();
            step = 1;
            needs_redraw = 1;
          }
        } else if (step == 1) {
          if (!g_mounts[g_selected_mount_idx].is_mounted) {
            mount_partition_interactive(g_mounts[g_selected_mount_idx].name);
            refresh_mounts();
            needs_redraw = 1;
          } else if (check_storage_ready_or_modal(g_selected_mount_idx, 0)) {
            save_mount_preference(g_mounts[g_selected_mount_idx].name);
            save_configured_userdata_mb(g_mounts[g_selected_mount_idx].name,
                                        kUserdataSizesMb[g_userdata_size_idx]);
            step = 2;
          } else {
            needs_redraw = 1;
          }
        } else if (step == 3) {
          MountFileStatus st;
          memset(&st, 0, sizeof(st));
          check_mount_files(g_mounts[g_selected_mount_idx].name, &st);
          if (last_errors == 0 && are_keyfiles_present_on_mount(&st)) {
            if (!st.system_img_present || !st.vendor_img_present) {
              if (check_storage_ready_or_modal(g_selected_mount_idx, 0)) {
                download_android_images(g_mounts[g_selected_mount_idx].name);
              }
              refresh_mounts();
              needs_redraw = 1;
            } else if (check_storage_ready_or_modal(g_selected_mount_idx, 1)) {
              return 1;
            } else {
              needs_redraw = 1;
            }
          } else {
            refresh_mounts();
            step = 1;
            needs_redraw = 1;
          }
        }
      }
    }

    if (pad.buttons) {
      if (pad.buttons & SCE_CTRL_START) {
        wait_ctrl_release();
        return 0;
      } else if (step == 1 && (pad.buttons & (SCE_CTRL_UP | SCE_CTRL_LEFT))) {
        g_selected_mount_idx = (g_selected_mount_idx + (int)NUM_MOUNTS - 1) % (int)NUM_MOUNTS;
        sync_userdata_size_from_mount(g_mounts[g_selected_mount_idx].name);
        needs_redraw = 1;
        sceKernelDelayThread(150 * 1000);
      } else if (step == 1 && (pad.buttons & (SCE_CTRL_DOWN | SCE_CTRL_RIGHT))) {
        g_selected_mount_idx = (g_selected_mount_idx + 1) % (int)NUM_MOUNTS;
        sync_userdata_size_from_mount(g_mounts[g_selected_mount_idx].name);
        needs_redraw = 1;
        sceKernelDelayThread(150 * 1000);
      } else if (step == 1 && (pad.buttons & (SCE_CTRL_LTRIGGER | SCE_CTRL_L1))) {
        set_userdata_size_idx(g_mounts[g_selected_mount_idx].name, g_userdata_size_idx - 1);
        needs_redraw = 1;
        sceKernelDelayThread(150 * 1000);
      } else if (step == 1 && (pad.buttons & (SCE_CTRL_RTRIGGER | SCE_CTRL_R1))) {
        set_userdata_size_idx(g_mounts[g_selected_mount_idx].name, g_userdata_size_idx + 1);
        needs_redraw = 1;
        sceKernelDelayThread(150 * 1000);
      } else if (pad.buttons & SCE_CTRL_CIRCLE) {
        wait_ctrl_release();
        if (step == 0 || step == 3) return 0;
        if (step == 1) {
          step = 0;
          needs_redraw = 1;
        }
      } else if (pad.buttons & SCE_CTRL_CROSS) {
        wait_ctrl_release();
        if (step == 0) {
          if (bundled_ok) {
            refresh_mounts();
            step = 1;
            needs_redraw = 1;
          }
        } else if (step == 1) {
          if (!g_mounts[g_selected_mount_idx].is_mounted) {
            mount_partition_interactive(g_mounts[g_selected_mount_idx].name);
            refresh_mounts();
            needs_redraw = 1;
          } else if (check_storage_ready_or_modal(g_selected_mount_idx, 0)) {
            save_mount_preference(g_mounts[g_selected_mount_idx].name);
            save_configured_userdata_mb(g_mounts[g_selected_mount_idx].name,
                                        kUserdataSizesMb[g_userdata_size_idx]);
            step = 2;
          } else {
            needs_redraw = 1;
          }
        } else if (step == 3) {
          MountFileStatus st;
          memset(&st, 0, sizeof(st));
          check_mount_files(g_mounts[g_selected_mount_idx].name, &st);
          if (last_errors == 0 && are_keyfiles_present_on_mount(&st)) {
            if (!st.system_img_present || !st.vendor_img_present) {
              if (check_storage_ready_or_modal(g_selected_mount_idx, 0)) {
                download_android_images(g_mounts[g_selected_mount_idx].name);
              }
              refresh_mounts();
              needs_redraw = 1;
            } else if (check_storage_ready_or_modal(g_selected_mount_idx, 1)) {
              return 1;
            } else {
              needs_redraw = 1;
            }
          } else {
            refresh_mounts();
            step = 1;
            needs_redraw = 1;
          }
        }
      }
    }
  }
}

static int copy_boot_files_to_mount(const char *mount) {
  char linux_dir[64];
  snprintf(linux_dir, sizeof(linux_dir), "%sandroid", mount);
  sceIoMkdir(linux_dir, 0777);

  static const char *const boot_files[] = {
      "zImage",
      "vita.dtb",
      "vita1000.dtb",
      "vita2000.dtb",
      "pstv.dtb",
      "payload.bin",
      "baremetal-loader.skprx",
      "baremetal-loader_360.skprx",
  };

  int count = sizeof(boot_files) / sizeof(boot_files[0]);
  int copied_count = 0;

  for (int i = 0; i < count; i++) {
    char src[256];
    char dst[256];
    snprintf(src, sizeof(src), "app0:data/%s", boot_files[i]);
    if (!file_exists(src)) {
      snprintf(src, sizeof(src), "ux0:android/%s", boot_files[i]);
    }
    if (!file_exists(src)) {
      continue;
    }

    snprintf(dst, sizeof(dst), "%sandroid/%s", mount, boot_files[i]);

    char label_buf[256];
    snprintf(label_buf, sizeof(label_buf), "Copying: %s", boot_files[i]);
    float prog = (float)i / (float)count;
    draw_progress_modal("COPYING BOOT FILES", label_buf, prog, "Transferring bootloader and kernel...", NULL);

    if (copy_file(src, dst, 1) == 0) {
      copied_count++;
    }
  }

  extract_vip_firmware(mount);
  write_vpk_version_marker(mount);

  /* Synchronize storage devices to flush all newly copied files and metadata */
  sceIoSync("ux0:", 0);
  sceIoSync("ur0:", 0);

  char status_str[128];
  snprintf(status_str, sizeof(status_str), "Copied %d boot files to %sandroid/ successfully!", copied_count, mount);
  draw_progress_modal("COPY COMPLETE", status_str, 1.0f, "Target partition updated.", "TAP SCREEN OR PRESS CROSS TO CONTINUE");
  sceKernelDelayThread(400 * 1000);
  wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_START | SCE_CTRL_CIRCLE);
  return 0;
}

static void view_boot_log(void) {
  const char *log_paths[] = {LOG_PATH_UX0, LOG_PATH_UR0};
  const char *found_path = NULL;
  SceUID fd = -1;

  for (size_t i = 0; i < sizeof(log_paths) / sizeof(log_paths[0]); i++) {
    fd = sceIoOpen(log_paths[i], SCE_O_RDONLY, 0);
    if (fd >= 0) {
      found_path = log_paths[i];
      break;
    }
  }

  if (fd < 0) {
    draw_progress_modal("BOOT LOG NOT FOUND", "No boot_debug.log found on ux0: or ur0:.", 0.0f, "Launch Android via Debug Boot to generate a log.", "TAP SCREEN OR PRESS CROSS TO RETURN");
    sceKernelDelayThread(400 * 1000);
    wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_START | SCE_CTRL_CIRCLE);
    return;
  }

  static char log_buffer[32768];
  memset(log_buffer, 0, sizeof(log_buffer));
  int rd = sceIoRead(fd, log_buffer, sizeof(log_buffer) - 1);
  sceIoClose(fd);

  if (rd <= 0) {
    draw_progress_modal("BOOT LOG EMPTY", "Log file is 0 bytes.", 0.0f, "Launch Android to generate diagnostic entries.", "TAP SCREEN OR PRESS CROSS TO RETURN");
    sceKernelDelayThread(400 * 1000);
    wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_START | SCE_CTRL_CIRCLE);
    return;
  }

  #define MAX_LOG_LINES 512
  static char *lines[MAX_LOG_LINES];
  int line_count = 0;

  lines[line_count++] = log_buffer;
  for (int i = 0; i < rd && line_count < MAX_LOG_LINES; i++) {
    if (log_buffer[i] == '\r') {
      log_buffer[i] = '\0';
    } else if (log_buffer[i] == '\n') {
      log_buffer[i] = '\0';
      if (i + 1 < rd) {
        lines[line_count++] = &log_buffer[i + 1];
      }
    }
  }

  int scroll_offset = 0;
  const int page_size = 26;

  GuiRect r_back = {780, 14, 160, 36};
  GuiRect r_up = {888, 76, 52, 216};
  GuiRect r_dn = {888, 308, 52, 216};

  int log_needs_redraw = 1;

  while (1) {
    if (log_needs_redraw) {
      gui_clear_screen();

      /* M3 Top App Bar */
      gui_draw_rect(0, 0, SCREEN_W, 64, MD3_DARK_SURFACE_CONTAINER_LOW);
      gui_draw_rect(0, 64, SCREEN_W, 1, MD3_DARK_OUTLINE_VARIANT);
      gui_draw_rounded_rect(20, 18, 6, 28, 3, MD3_DARK_PRIMARY);
      gui_draw_md3_text(36, 10, "Boot Debug Log", MD3_DARK_ON_SURFACE, MD3_FONT_TITLE_LG);
      char path_buf[128];
      snprintf(path_buf, sizeof(path_buf), "%s (%d lines)", found_path, line_count);
      gui_draw_md3_text_clipped(36, 40, 720, path_buf, MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);

      gui_draw_md3_button(&r_back, "Back", NULL, "O", MD3_BTN_COMPACT_TONAL, 0);

      /* M3 Terminal Log Container */
      GuiRect r_log = {20, 76, 856, 448};
      gui_draw_md3_card(&r_log, MD3_RADIUS_LG, MD3_DARK_SURFACE_CONTAINER_LOWEST, MD3_DARK_OUTLINE_VARIANT, 1);

      /* Render text lines */
      int end_line = scroll_offset + page_size;
      if (end_line > line_count) end_line = line_count;

      for (int l = scroll_offset; l < end_line; l++) {
        if (lines[l]) {
          uint32_t text_col = MD3_DARK_ON_SURFACE;
          if (strstr(lines[l], "[FAIL]") || strstr(lines[l], "Error") || strstr(lines[l], "error")) {
            text_col = MD3_DARK_ERROR;
          } else if (strstr(lines[l], "[OK]") || strstr(lines[l], "Success")) {
            text_col = MD3_DARK_TERTIARY;
          } else if (strstr(lines[l], "[WARN]") || strstr(lines[l], "Warning")) {
            text_col = MD3_DARK_WARNING;
          } else if (strstr(lines[l], "===") || strstr(lines[l], "PlayStation")) {
            text_col = MD3_DARK_PRIMARY;
          }

          gui_draw_md3_text_clipped(34, 90 + (l - scroll_offset) * 16, 822, lines[l], text_col, MD3_FONT_MONO_SM);
        }
      }

      /* Vertical Scrollbar Track & Thumb */
      int sb_x = 866;
      int sb_y = 90;
      int sb_h = 420;
      gui_draw_rounded_rect(sb_x, sb_y, 4, sb_h, 2, MD3_DARK_SURFACE_CONTAINER_HIGH);
      if (line_count > page_size) {
        int thumb_h = (page_size * sb_h) / line_count;
        if (thumb_h < 28) thumb_h = 28;
        int max_off = line_count - page_size;
        int thumb_y = sb_y + (scroll_offset * (sb_h - thumb_h)) / max_off;
        gui_draw_rounded_rect(sb_x, thumb_y, 4, thumb_h, 2, MD3_DARK_PRIMARY);
      } else {
        gui_draw_rounded_rect(sb_x, sb_y, 4, sb_h, 2, MD3_DARK_PRIMARY);
      }

      /* Scroll touch controls on right */
      gui_draw_md3_button(&r_up, "Up", NULL, "^", MD3_BTN_TONAL, 0);
      gui_draw_md3_button(&r_dn, "Down", NULL, "v", MD3_BTN_TONAL, 0);

      gui_swap_buffers();
      log_needs_redraw = 0;
    } else {
      gui_wait_vblank();
    }

    /* Poll touch and gamepad */
    GuiTouchState ts;
    gui_touch_poll(&ts);

    if (ts.just_pressed) {
      if (gui_hit_test(&r_back, ts.x, ts.y)) break;
      if (gui_hit_test(&r_up, ts.x, ts.y)) {
        scroll_offset -= 12;
        if (scroll_offset < 0) scroll_offset = 0;
        log_needs_redraw = 1;
      }
      if (gui_hit_test(&r_dn, ts.x, ts.y)) {
        scroll_offset += 12;
        if (scroll_offset > line_count - page_size) scroll_offset = line_count - page_size;
        if (scroll_offset < 0) scroll_offset = 0;
        log_needs_redraw = 1;
      }
    }

    SceCtrlData pad;
    sceCtrlPeekBufferPositive(0, &pad, 1);
    if (pad.buttons & (SCE_CTRL_CIRCLE | SCE_CTRL_START | SCE_CTRL_CROSS)) {
      while (1) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        if (!(pad.buttons & (SCE_CTRL_CIRCLE | SCE_CTRL_START | SCE_CTRL_CROSS))) break;
        gui_wait_vblank();
      }
      break;
    }
    if (pad.buttons & (SCE_CTRL_UP | SCE_CTRL_LTRIGGER)) {
      scroll_offset -= (pad.buttons & SCE_CTRL_LTRIGGER) ? 14 : 2;
      if (scroll_offset < 0) scroll_offset = 0;
      log_needs_redraw = 1;
      sceKernelDelayThread(80 * 1000);
    }
    if (pad.buttons & (SCE_CTRL_DOWN | SCE_CTRL_RTRIGGER)) {
      scroll_offset += (pad.buttons & SCE_CTRL_RTRIGGER) ? 14 : 2;
      if (scroll_offset > line_count - page_size) scroll_offset = line_count - page_size;
      if (scroll_offset < 0) scroll_offset = 0;
      log_needs_redraw = 1;
      sceKernelDelayThread(80 * 1000);
    }
  }
}

static void boot_linux(const char *mount, int debug_mode) {
  int mount_idx = find_mount_index(mount);
  if (mount_idx >= 0 && !check_storage_ready_or_modal(mount_idx, 1)) {
    return;
  }
  {
    MountFileStatus boot_st;
    memset(&boot_st, 0, sizeof(boot_st));
    check_mount_files(mount, &boot_st);
    if (!boot_st.userdata_img_present) {
      save_configured_userdata_mb(mount, kUserdataSizesMb[g_userdata_size_idx]);
    }
  }

  debug_log_init();

  debug_log_printf(COLOR_CYAN,
                   "========================================================\n");
  debug_log_printf(COLOR_CYAN,
                   " PlayStation Vita Android 8.1 Bootstrapper\n");
  debug_log_printf(COLOR_CYAN,
                   "========================================================\n\n");
  debug_log_printf(COLOR_WHITE, " Target Storage Mount: %s\n", mount);
  debug_log_printf(COLOR_WHITE, " Log File: %s\n\n", g_active_log_path);

  /* Step 1: Hardware Environment */
  debug_log_printf(COLOR_YELLOW, "[1/5] Hardware & Firmware Environment:\n");
  SceKernelFwInfo fw;
  memset(&fw, 0, sizeof(fw));
  fw.size = sizeof(fw);
  int has_fw = (_vshSblGetSystemSwVersion(&fw) >= 0);
  if (has_fw) {
    debug_log_printf(COLOR_WHITE, "   - Firmware Version:      %s (0x%08X)\n",
                     fw.versionString, fw.version);
  } else {
    debug_log_printf(COLOR_WHITE,
                     "   - Firmware Version:      Unknown (query failed)\n");
  }

  int model_raw = sceKernelGetModel();
  int is_vita = vshSblAimgrIsVITA();
  int is_dolce = vshSblAimgrIsDolce();
  int is_mc_emu = vshSysconIsMCEmuCapable();
  int has_wwan = vshSysconHasWWAN();

  const char *model_desc = "Unknown Model";
  if (is_dolce) {
    model_desc = "PlayStation TV / Vita TV (Dolce, VTE-1000)";
  } else if (is_mc_emu) {
    model_desc = "PS Vita Slim (LCD, PCH-2000 series)";
  } else {
    model_desc = has_wwan ? "PS Vita 1000 3G/Wi-Fi (OLED, PCH-1100 series)"
                          : "PS Vita 1000 Wi-Fi (OLED, PCH-1000 series)";
  }
  debug_log_printf(COLOR_WHITE, "   - Detected Hardware:     %s\n", model_desc);
  debug_log_printf(
      COLOR_GREY,
      "     (Model ID: 0x%08X | VITA: %d | Dolce: %d | MCEmu: %d)\n",
      model_raw, is_vita, is_dolce, is_mc_emu);

  int mc_res = mount_partition("xmc0:");
  debug_log_printf(COLOR_WHITE, "   - Sony Memory Card:      %s\n",
                   (mc_res >= 0) ? "INSERTED (MSIF interface active)"
                                 : "NOT INSERTED or absent");

  /* Step 2: Storage Partitions */
  debug_log_printf(COLOR_YELLOW, "\n[2/5] Storage Partitions Status:\n");
  for (size_t i = 0; i < NUM_MOUNTS; i++) {
    char total_str[16];
    char free_str[16];
    format_size(g_mounts[i].total_bytes, total_str, sizeof(total_str));
    format_size(g_mounts[i].free_bytes, free_str, sizeof(free_str));

    int is_target = (strcmp(g_mounts[i].name, mount) == 0);
    if (g_mounts[i].is_mounted) {
      debug_log_printf(
          COLOR_GREEN,
          "   - %-6s : [MOUNTED] (%s free of %s)%s\n",
          g_mounts[i].name, free_str, total_str,
          is_target ? " *TARGET*" : "");
    } else {
      debug_log_printf(COLOR_GREY, "   - %-6s : [NOT MOUNTED]\n",
                       g_mounts[i].name);
    }
  }

  /* Step 3: Kernel & DTB Files */
  debug_log_printf(COLOR_YELLOW, "\n[3/5] Kernel & DTB Files (%sandroid/):\n",
                   mount);
  char path[128];
  uint64_t file_sz = 0;
  int readable = 0;
  int critical_errors = 0;

  snprintf(path, sizeof(path), "%sandroid/zImage", mount);
  if (inspect_file(path, &file_sz, &readable) == 0 && file_sz > 0) {
    char sz_str[16];
    format_size(file_sz, sz_str, sizeof(sz_str));
    debug_log_printf(COLOR_GREEN,
                     "   - zImage:                PRESENT (%s / %u bytes) [OK]\n",
                     sz_str, (unsigned int)file_sz);
  } else {
    debug_log_printf(COLOR_RED,
                     "   - zImage:                MISSING or unreadable! [FAIL]\n");
    critical_errors++;
  }

  /* Check Model-Specific DTB */
  const char *expected_dtb_rel = "vita.dtb";
  if (is_dolce) {
    expected_dtb_rel = "pstv.dtb";
  } else if (is_mc_emu) {
    expected_dtb_rel = "vita2000.dtb";
  } else {
    expected_dtb_rel = "vita1000.dtb";
  }

  snprintf(path, sizeof(path), "%sandroid/%s", mount, expected_dtb_rel);
  if (inspect_file(path, &file_sz, &readable) == 0 && file_sz > 0) {
    debug_log_printf(COLOR_GREEN,
                     "   - %-22s PRESENT (%u bytes) [MATCHES HARDWARE]\n",
                     expected_dtb_rel, (unsigned int)file_sz);
  } else {
    debug_log_printf(COLOR_YELLOW,
                     "   - %-22s NOT FOUND (testing fallback)\n",
                     expected_dtb_rel);
    snprintf(path, sizeof(path), "%sandroid/vita.dtb", mount);
    if (inspect_file(path, &file_sz, &readable) == 0 && file_sz > 0) {
      debug_log_printf(COLOR_GREEN,
                       "   - vita.dtb (fallback):   PRESENT (%u bytes) [OK]\n",
                       (unsigned int)file_sz);
    } else {
      debug_log_printf(
          COLOR_RED,
          "   - vita.dtb (fallback):   MISSING! No valid DTB found! [FAIL]\n");
      critical_errors++;
    }
  }

  /* Step 4: Baremetal Loader Files & Multi-Path Fallbacks */
  debug_log_printf(COLOR_YELLOW, "\n[4/5] Baremetal Loader Pre-Flight:\n");

  int payload_found = 0;
  snprintf(path, sizeof(path), "%sandroid/payload.bin", mount);
  if (inspect_file(path, &file_sz, &readable) == 0 && file_sz > 0) {
    debug_log_printf(
        COLOR_GREEN,
        "   - Target payload.bin:    PRESENT (%sandroid/payload.bin, %u bytes) [OK]\n",
        mount, (unsigned int)file_sz);
    payload_found = 1;
  }

  if (inspect_file("ux0:android/payload.bin", &file_sz, &readable) == 0 && file_sz > 0) {
    payload_found = 1;
  }

  if (!payload_found) {
    debug_log_printf(COLOR_RED, "   - payload.bin:           CRITICAL MISSING! [FAIL]\n");
    critical_errors++;
  }

  char mod_path[128];
  snprintf(mod_path, sizeof(mod_path), "%sandroid/baremetal-loader.skprx", mount);
  int loader_found = 0;
  if (inspect_file(mod_path, &file_sz, &readable) == 0 && file_sz > 0) {
    loader_found = 1;
  }
  if (inspect_file("ux0:android/baremetal-loader.skprx", &file_sz, &readable) == 0 && file_sz > 0) {
    loader_found = 1;
  }

  if (!loader_found) {
    debug_log_printf(COLOR_RED, "   - loader.skprx:          CRITICAL MISSING! [FAIL]\n");
    critical_errors++;
  }

  /* Step 5: Pre-Flight Assessment */
  debug_log_printf(COLOR_YELLOW, "\n[5/5] Pre-Flight Assessment & Handover:\n");

  if (critical_errors > 0) {
    debug_log_printf(COLOR_RED, "   [FAIL] Pre-flight halted with %d critical error(s)!\n", critical_errors);
    draw_progress_modal("PRE-FLIGHT VALIDATION FAILED", "Required kernel or loader files missing.", 0.0f, "Check boot_debug.log or tap Install Android.", "TAP SCREEN OR PRESS CROSS TO RETURN");
    debug_log_close();
    sceKernelDelayThread(400 * 1000);
    wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_START | SCE_CTRL_CIRCLE);
    return;
  }

  debug_log_printf(COLOR_GREEN, "   [OK] All required boot files and pre-flight checks verified!\n");

  if (debug_mode) {
    debug_log_printf(COLOR_YELLOW, "\nControls: [X] Proceed | [CIRCLE] Cancel\n");
    draw_progress_modal("DEBUG BOOT: PRE-FLIGHT VERIFIED", "Diagnostic log recorded to boot_debug.log.", 1.0f, "Press CROSS to launch Android, or CIRCLE to cancel.", "CROSS: LAUNCH  |  CIRCLE: CANCEL");
    uint32_t choice = wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
    if (choice & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
      debug_log_close();
      return;
    }
  }

  /* Modal launch announcement */
  draw_progress_modal("LAUNCHING LINUX 6.12", "Handover in progress: Transitioning via Syscon...", 0.9f, "Screen will turn black as soft-reset transitions into Android.", NULL);
  sceKernelDelayThread(400 * 1000);

  /* Flush and close debug log before module launch */
  debug_log_close();

  /* Sync all storage devices so SD2Vita / Sony memory cards are fully committed */
  sceIoSync("ux0:", 0);
  sceIoSync("ur0:", 0);
  sceKernelDelayThread(500 * 1000);

  /* Initiate loader module launch */
  tai_module_args_t argg;
  argg.size = sizeof(argg);
  argg.pid = KERNEL_PID;
  argg.args = strlen(mount) + 1;
  argg.argp = (void *)mount;
  argg.flags = 0;

  SceUID mod_id = -1;
  if (file_exists(mod_path)) {
    mod_id = taiLoadStartKernelModuleForUser(mod_path, &argg);
  }
  if (mod_id < 0 && file_exists("ux0:android/baremetal-loader.skprx")) {
    mod_id = taiLoadStartKernelModuleForUser("ux0:android/baremetal-loader.skprx", &argg);
  }
  if (mod_id < 0) {
    char mod_360[128];
    snprintf(mod_360, sizeof(mod_360), "%sandroid/baremetal-loader_360.skprx", mount);
    if (file_exists(mod_360)) {
      mod_id = taiLoadStartKernelModuleForUser(mod_360, &argg);
    } else if (file_exists("ux0:android/baremetal-loader_360.skprx")) {
      mod_id = taiLoadStartKernelModuleForUser("ux0:android/baremetal-loader_360.skprx", &argg);
    }
  }

  if (mod_id < 0) {
    draw_progress_modal("KERNEL MODULE LAUNCH FAILED", "Could not start baremetal-loader.skprx.", 0.0f, "Check boot_debug.log for error code.", "TAP SCREEN OR PRESS CROSS TO RETURN");
    debug_log_close();
    sceKernelDelayThread(400 * 1000);
    wait_button_press(SCE_CTRL_START | SCE_CTRL_CROSS | SCE_CTRL_CIRCLE);
    return;
  }

  debug_log_close();
  sceKernelDelayThread(400 * 1000);
}

#define DRIVE_LIST_X 20
#define DRIVE_LIST_Y 96
#define DRIVE_LIST_W 432

static void compute_drive_list_metrics(int visible_count, int *out_card_h, int *out_card_gap, int *out_toggle_y, int *out_toggle_h) {
  int card_h = g_show_all_drives ? 46 : 78;
  int card_gap = g_show_all_drives ? 5 : 10;
  if (visible_count > 0) {
    int max_list_h = 404 - DRIVE_LIST_Y;
    while (visible_count * card_h + (visible_count - 1) * card_gap > max_list_h && card_h > 36) {
      card_h -= 2;
    }
  }
  *out_card_h = card_h;
  *out_card_gap = card_gap;
  *out_toggle_y = DRIVE_LIST_Y + visible_count * (card_h + card_gap) + 2;
  *out_toggle_h = g_show_all_drives ? 30 : 34;
}

static int prompt_boot_update_dialog(const char *mount, const char *installed_ver) {
  GuiRect r_modal = {140, 120, 680, 304};
  GuiRect r_skip = {172, 344, 240, 62};
  GuiRect r_upd  = {548, 344, 240, 62};

  wait_ctrl_release();

  while (1) {
    gui_clear_screen();
    gui_draw_md3_card(&r_modal, MD3_RADIUS_XXL, MD3_DARK_SURFACE_CONTAINER_HIGH, MD3_DARK_OUTLINE_VARIANT, 1);
    gui_draw_icon_status(188, 166, MD3_ICON_WARNING, MD3_DARK_WARNING, MD3_DARK_ON_WARNING);
    gui_draw_md3_text(216, 150, "Boot Files Update Available", MD3_DARK_ON_SURFACE, MD3_FONT_TITLE_LG);
    gui_draw_rect(172, 198, 616, 1, MD3_DARK_OUTLINE_VARIANT);

    char l1[128], l2[128];
    snprintf(l1, sizeof(l1), "Installed on %sandroid/:  %s", mount, installed_ver ? installed_ver : "legacy");
    snprintf(l2, sizeof(l2), "Bundled in app:       %s", CURRENT_APP_VERSION);
    gui_draw_md3_text(172, 216, l1, MD3_DARK_WARNING, MD3_FONT_MONO_SM);
    gui_draw_md3_text(172, 238, l2, MD3_DARK_TERTIARY, MD3_FONT_MONO_SM);

    gui_draw_md3_text(172, 272, "Updating refreshes zImage, device trees, and baremetal loaders.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
    gui_draw_md3_text(172, 296, "Your Wi-Fi config and Android 8.1 Go container remain untouched.", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);

    gui_draw_md3_button(&r_skip, "Boot Anyway", "Keep current files", "O", MD3_BTN_TONAL, 0);
    gui_draw_md3_button(&r_upd, "Update Now", "Install new boot files", "X", MD3_BTN_FILLED_PRIMARY, 0);
    gui_swap_buffers();

    GuiTouchState ts;
    memset(&ts, 0, sizeof(ts));
    SceCtrlData pad;
    while (1) {
      gui_touch_poll(&ts);
      sceCtrlPeekBufferPositive(0, &pad, 1);
      if (ts.just_pressed) {
        if (gui_hit_test(&r_upd, ts.x, ts.y)) return 1;
        if (gui_hit_test(&r_skip, ts.x, ts.y)) return 0;
      }
      if (pad.buttons & SCE_CTRL_CROSS) {
        wait_ctrl_release();
        return 1;
      }
      if (pad.buttons & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
        wait_ctrl_release();
        return 0;
      }
      gui_wait_vblank();
    }
  }
}

static void render_main_ui(const MountFileStatus *status, int installed, int has_bundled, int pressed_btn,
                           const GuiRect *r_update, const GuiRect *r_exit, const GuiRect *r_btn1, const GuiRect *r_btn2,
                           const GuiRect *r_btn3, const GuiRect *r_btn4) {
  gui_clear_screen();

  /* M3 Top App Bar */
  gui_draw_rect(0, 0, SCREEN_W, 64, MD3_DARK_SURFACE_CONTAINER_LOW);
  gui_draw_rect(0, 64, SCREEN_W, 1, MD3_DARK_OUTLINE_VARIANT);
  gui_draw_rounded_rect(20, 18, 6, 28, 3, MD3_DARK_PRIMARY);
  gui_draw_md3_text(36, 9, "AndroidOnVita", MD3_DARK_ON_SURFACE, MD3_FONT_TITLE_LG);
  int title_w = gui_measure_md3_text(MD3_FONT_TITLE_LG, "AndroidOnVita");
  gui_draw_md3_chip(36 + title_w + 12, 13, CURRENT_APP_VERSION, MD3_DARK_PRIMARY_CONTAINER, MD3_DARK_ON_PRIMARY_CONTAINER, MD3_RGBA(0, 0, 0, 0));
  gui_draw_md3_text(36, 41, "PlayStation Vita Android 8.1 Launcher", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);

  gui_draw_md3_button(r_update, "Updates", NULL, "L", MD3_BTN_COMPACT_TONAL, pressed_btn == 6);
  gui_draw_md3_button(r_exit, "Exit", NULL, "START", MD3_BTN_COMPACT_TONAL, pressed_btn == 5);

  /* Left Pane: Storage Targets */
  gui_draw_md3_text(DRIVE_LIST_X, 74,
                    g_show_all_drives ? "STORAGE TARGETS (ALL DRIVES)" : "STORAGE TARGETS (MOUNTED)",
                    MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);

  int visible_indices[NUM_MOUNTS];
  int visible_count = 0;
  for (size_t i = 0; i < NUM_MOUNTS; i++) {
    if (g_show_all_drives || g_mounts[i].is_mounted) {
      visible_indices[visible_count++] = (int)i;
    }
  }
  if (visible_count == 0) {
    for (size_t i = 0; i < NUM_MOUNTS; i++) {
      visible_indices[visible_count++] = (int)i;
    }
  }

  int card_h = 0, card_gap = 0, y_toggle = 0, toggle_h = 0;
  compute_drive_list_metrics(visible_count, &card_h, &card_gap, &y_toggle, &toggle_h);

  for (int v = 0; v < visible_count; v++) {
    int i = visible_indices[v];
    int is_sel = (i == g_selected_mount_idx);
    GuiRect r_card = {DRIVE_LIST_X, DRIVE_LIST_Y + v * (card_h + card_gap), DRIVE_LIST_W, card_h};

    uint32_t bg = is_sel ? MD3_DARK_SURFACE_CONTAINER_HIGH : MD3_DARK_SURFACE_CONTAINER;
    uint32_t bdr = is_sel ? MD3_DARK_PRIMARY : MD3_DARK_OUTLINE_VARIANT;
    gui_draw_md3_card(&r_card, MD3_RADIUS_LG, bg, bdr, is_sel ? 2 : 1);

    if (is_sel) {
      gui_draw_rounded_rect(r_card.x + 6, r_card.y + 10, 4, r_card.h - 20, 2, MD3_DARK_PRIMARY);
    }

    int text_x = r_card.x + (is_sel ? 18 : 14);
    char title_str[64];
    snprintf(title_str, sizeof(title_str), "%s (%s)", g_mounts[i].name, g_mounts[i].label);

    /* Right-aligned status chip */
    int chip_x_right = r_card.x + r_card.w - 12;
    if (g_mounts[i].is_mounted) {
      uint64_t card_req = compute_required_space_bytes(g_mounts[i].name);
      if (!g_mounts[i].is_supported) {
        int cw = gui_draw_md3_chip_right(chip_x_right, r_card.y + 10, "Unsupported", MD3_DARK_ERROR_CONTAINER, MD3_DARK_ON_ERROR_CONTAINER, MD3_RGBA(0, 0, 0, 0));
        chip_x_right -= (cw + 6);
      } else if (g_mounts[i].total_bytes > 0 && g_mounts[i].free_bytes < card_req) {
        int cw = gui_draw_md3_chip_right(chip_x_right, r_card.y + 10, "Low Space", MD3_DARK_WARNING_CONTAINER, MD3_DARK_ON_WARNING_CONTAINER, MD3_RGBA(0, 0, 0, 0));
        chip_x_right -= (cw + 6);
      } else {
        int cw = gui_draw_md3_chip_right(chip_x_right, r_card.y + 10, "Mounted", MD3_DARK_TERTIARY_CONTAINER, MD3_DARK_ON_TERTIARY_CONTAINER, MD3_RGBA(0, 0, 0, 0));
        chip_x_right -= (cw + 6);
      }
    } else {
      int cw = gui_draw_md3_chip_right(chip_x_right, r_card.y + 10, "Unmounted", MD3_DARK_SURFACE_CONTAINER_HIGHEST, MD3_DARK_ON_SURFACE_VARIANT, MD3_RGBA(0, 0, 0, 0));
      chip_x_right -= (cw + 6);
    }

    if (strcmp(g_mounts[i].name, "ux0:") == 0 && g_mounts[i].is_supported) {
      int cw = gui_draw_md3_chip_right(chip_x_right, r_card.y + 10, "Recommended", MD3_DARK_PRIMARY_CONTAINER, MD3_DARK_ON_PRIMARY_CONTAINER, MD3_RGBA(0, 0, 0, 0));
      chip_x_right -= (cw + 6);
    }

    gui_draw_md3_text_clipped(text_x, r_card.y + 10, chip_x_right - text_x - 6, title_str,
                              is_sel ? MD3_DARK_PRIMARY : MD3_DARK_ON_SURFACE, MD3_FONT_TITLE_MD);

    if (card_h >= 66) {
      if (g_mounts[i].is_mounted) {
        char total_str[16], free_str[16], sub_str[64];
        format_size(g_mounts[i].total_bytes, total_str, sizeof(total_str));
        format_size(g_mounts[i].free_bytes, free_str, sizeof(free_str));
        snprintf(sub_str, sizeof(sub_str), "%s free of %s", free_str, total_str);
        gui_draw_md3_text(text_x, r_card.y + 37, sub_str, MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);

        float used_ratio = 0.0f;
        if (g_mounts[i].total_bytes > 0 && g_mounts[i].total_bytes >= g_mounts[i].free_bytes) {
          used_ratio = (float)(g_mounts[i].total_bytes - g_mounts[i].free_bytes) / (float)g_mounts[i].total_bytes;
        }
        gui_draw_md3_progress_bar(text_x, r_card.y + r_card.h - 14, r_card.w - (text_x - r_card.x) - 14, 5,
                                  used_ratio, MD3_DARK_SURFACE_CONTAINER_LOWEST,
                                  is_sel ? MD3_DARK_PRIMARY : MD3_DARK_SECONDARY);
      } else {
        gui_draw_md3_text(text_x, r_card.y + 42, "Not mounted or not inserted", MD3_DARK_OUTLINE, MD3_FONT_BODY_MD);
      }
    } else if (g_mounts[i].is_mounted) {
      char total_str[16], free_str[16], sub_str[64];
      format_size(g_mounts[i].total_bytes, total_str, sizeof(total_str));
      format_size(g_mounts[i].free_bytes, free_str, sizeof(free_str));
      snprintf(sub_str, sizeof(sub_str), "%s free / %s", free_str, total_str);
      gui_draw_md3_text(text_x, r_card.y + 27, sub_str, MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
    }
  }

  /* Toggle button below partition list */
  GuiRect r_toggle = {DRIVE_LIST_X, y_toggle, DRIVE_LIST_W, toggle_h};
  gui_draw_md3_button(&r_toggle,
                      g_show_all_drives ? "Hide unmounted drives" : "Show all drives",
                      NULL, NULL, MD3_BTN_OUTLINED, 0);

  /* Right Pane: System Readiness Card */
  gui_draw_md3_text(468, 74, "SYSTEM READINESS", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
  GuiRect r_right = {468, 96, 472, 334};
  gui_draw_md3_card(&r_right, MD3_RADIUS_LG, MD3_DARK_SURFACE_CONTAINER, MD3_DARK_OUTLINE_VARIANT, 1);

  const char *target_mount = g_mounts[g_selected_mount_idx].name;
  int is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
  int is_target_supported = g_mounts[g_selected_mount_idx].is_supported;
  uint64_t target_req_bytes = compute_required_space_bytes(target_mount);
  int is_target_low_space = (is_target_mounted && is_target_supported &&
                             g_mounts[g_selected_mount_idx].total_bytes > 0 &&
                             g_mounts[g_selected_mount_idx].free_bytes < target_req_bytes);

  /* Readiness Banner */
  GuiRect r_banner = {482, 108, 444, 54};
  if (!is_target_mounted) {
    gui_draw_md3_card(&r_banner, MD3_RADIUS_MD, MD3_DARK_ERROR_CONTAINER, MD3_RGBA(0, 0, 0, 0), 0);
    gui_draw_icon_status(506, 135, MD3_ICON_ERROR, MD3_DARK_ERROR, MD3_DARK_ON_ERROR);
    gui_draw_md3_text(528, 115, "Target unmounted", MD3_DARK_ON_ERROR_CONTAINER, MD3_FONT_TITLE_MD);
    gui_draw_md3_text(528, 138, "Select Mount Drive below or press X", MD3_DARK_ON_ERROR_CONTAINER, MD3_FONT_LABEL_SM);
  } else if (!is_target_supported) {
    gui_draw_md3_card(&r_banner, MD3_RADIUS_MD, MD3_DARK_ERROR_CONTAINER, MD3_RGBA(0, 0, 0, 0), 0);
    gui_draw_icon_status(506, 135, MD3_ICON_ERROR, MD3_DARK_ERROR, MD3_DARK_ON_ERROR);
    gui_draw_md3_text(528, 115, "Unsupported storage", MD3_DARK_ON_ERROR_CONTAINER, MD3_FONT_TITLE_MD);
    gui_draw_md3_text_clipped(528, 138, 386, g_mounts[g_selected_mount_idx].block_reason, MD3_DARK_ON_ERROR_CONTAINER, MD3_FONT_LABEL_SM);
  } else if (is_target_low_space) {
    gui_draw_md3_card(&r_banner, MD3_RADIUS_MD, MD3_DARK_WARNING_CONTAINER, MD3_RGBA(0, 0, 0, 0), 0);
    gui_draw_icon_status(506, 135, MD3_ICON_WARNING, MD3_DARK_WARNING, MD3_DARK_ON_WARNING);
    gui_draw_md3_text(528, 115, "Insufficient free space", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_TITLE_MD);
    char lmsg[96], rbuf[16], fbuf[16];
    format_size(target_req_bytes, rbuf, sizeof(rbuf));
    format_size(g_mounts[g_selected_mount_idx].free_bytes, fbuf, sizeof(fbuf));
    snprintf(lmsg, sizeof(lmsg), "Need %s free, only %s available", rbuf, fbuf);
    gui_draw_md3_text_clipped(528, 138, 386, lmsg, MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_LABEL_SM);
  } else if (installed && status->version_mismatch) {
    gui_draw_md3_card(&r_banner, MD3_RADIUS_MD, MD3_DARK_WARNING_CONTAINER, MD3_RGBA(0, 0, 0, 0), 0);
    gui_draw_icon_status(506, 135, MD3_ICON_WARNING, MD3_DARK_WARNING, MD3_DARK_ON_WARNING);
    gui_draw_md3_text(528, 115, "Boot update available", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_TITLE_MD);
    char umsg[96];
    snprintf(umsg, sizeof(umsg), "%s installed -> %s bundled", status->installed_version, CURRENT_APP_VERSION);
    gui_draw_md3_text_clipped(528, 138, 386, umsg, MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_LABEL_SM);
  } else if (installed && (!status->system_img_present || !status->vendor_img_present)) {
    gui_draw_md3_card(&r_banner, MD3_RADIUS_MD, MD3_DARK_WARNING_CONTAINER, MD3_RGBA(0, 0, 0, 0), 0);
    gui_draw_icon_status(506, 135, MD3_ICON_WARNING, MD3_DARK_WARNING, MD3_DARK_ON_WARNING);
    gui_draw_md3_text(528, 115, "Android OS images needed", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_TITLE_MD);
    gui_draw_md3_text(528, 138, "Select Download OS or copy system + vendor images", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_LABEL_SM);
  } else if (installed) {
    gui_draw_md3_card(&r_banner, MD3_RADIUS_MD, MD3_DARK_TERTIARY_CONTAINER, MD3_RGBA(0, 0, 0, 0), 0);
    gui_draw_icon_status(506, 135, MD3_ICON_CHECK, MD3_DARK_TERTIARY, MD3_DARK_ON_TERTIARY);
    gui_draw_md3_text(528, 115, "Ready to boot Android", MD3_DARK_ON_TERTIARY_CONTAINER, MD3_FONT_TITLE_MD);
    gui_draw_md3_text(528, 138, "All required kernel and OS assets verified", MD3_DARK_ON_TERTIARY_CONTAINER, MD3_FONT_LABEL_SM);
  } else {
    gui_draw_md3_card(&r_banner, MD3_RADIUS_MD, MD3_DARK_WARNING_CONTAINER, MD3_RGBA(0, 0, 0, 0), 0);
    gui_draw_icon_status(506, 135, MD3_ICON_WARNING, MD3_DARK_WARNING, MD3_DARK_ON_WARNING);
    gui_draw_md3_text(528, 115, "Setup required", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_TITLE_MD);
    gui_draw_md3_text(528, 138, "Select Install Android below to copy bundled files", MD3_DARK_ON_WARNING_CONTAINER, MD3_FONT_LABEL_SM);
  }

  /* Asset verification rows */
  struct {
    const char *label;
    const char *chip_text;
    uint32_t chip_bg;
    uint32_t chip_fg;
  } asset_rows[6] = {
    { "Kernel Image (zImage)",
      status->kernel_present ? "Present" : "Missing",
      status->kernel_present ? MD3_DARK_TERTIARY_CONTAINER : MD3_DARK_ERROR_CONTAINER,
      status->kernel_present ? MD3_DARK_ON_TERTIARY_CONTAINER : MD3_DARK_ON_ERROR_CONTAINER },
    { "Device Tree (vita.dtb)",
      status->dtb_present ? "Present" : "Missing",
      status->dtb_present ? MD3_DARK_TERTIARY_CONTAINER : MD3_DARK_ERROR_CONTAINER,
      status->dtb_present ? MD3_DARK_ON_TERTIARY_CONTAINER : MD3_DARK_ON_ERROR_CONTAINER },
    { "Baremetal Loader (payload.bin)",
      status->payload_present ? "Present" : "Missing",
      status->payload_present ? MD3_DARK_TERTIARY_CONTAINER : MD3_DARK_ERROR_CONTAINER,
      status->payload_present ? MD3_DARK_ON_TERTIARY_CONTAINER : MD3_DARK_ON_ERROR_CONTAINER },
    { "Kernel Plugin (loader.skprx)",
      status->loader_present ? "Present" : "Missing",
      status->loader_present ? MD3_DARK_TERTIARY_CONTAINER : MD3_DARK_ERROR_CONTAINER,
      status->loader_present ? MD3_DARK_ON_TERTIARY_CONTAINER : MD3_DARK_ON_ERROR_CONTAINER },
    { "Android OS (system + vendor)",
      (status->system_img_present && status->vendor_img_present) ? "Present" :
      ((status->system_img_present || status->vendor_img_present) ? "Partial" : "Missing"),
      (status->system_img_present && status->vendor_img_present) ? MD3_DARK_TERTIARY_CONTAINER : MD3_DARK_WARNING_CONTAINER,
      (status->system_img_present && status->vendor_img_present) ? MD3_DARK_ON_TERTIARY_CONTAINER : MD3_DARK_ON_WARNING_CONTAINER },
    { "Video Codec FW (vipimg.bin)",
      status->vip_fw_present ? "Extracted" : "Not extracted",
      status->vip_fw_present ? MD3_DARK_TERTIARY_CONTAINER : MD3_DARK_WARNING_CONTAINER,
      status->vip_fw_present ? MD3_DARK_ON_TERTIARY_CONTAINER : MD3_DARK_ON_WARNING_CONTAINER }
  };

  for (int r = 0; r < 6; r++) {
    int ry = 168 + r * 26;
    gui_draw_md3_text(486, ry + 2, asset_rows[r].label, MD3_DARK_ON_SURFACE, MD3_FONT_BODY_MD);
    gui_draw_md3_chip_right(924, ry, asset_rows[r].chip_text, asset_rows[r].chip_bg, asset_rows[r].chip_fg, MD3_RGBA(0, 0, 0, 0));
    if (r < 5) {
      gui_draw_rect(486, ry + 24, 438, 1, MD3_DARK_OUTLINE_VARIANT);
    }
  }

  gui_draw_rect(482, 326, 444, 1, MD3_DARK_OUTLINE_VARIANT);

  /* Target metadata block */
  char dst_info[64];
  snprintf(dst_info, sizeof(dst_info), "%sandroid/", target_mount);
  gui_draw_md3_text(486, 336, "Destination", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
  gui_draw_md3_text(596, 336, dst_info, MD3_DARK_PRIMARY, MD3_FONT_MONO_SM);

  gui_draw_md3_text(486, 358, "Data Storage", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
  if (status->userdata_img_present) {
    char ud_path[96], ud_sz[16], ud_buf[64];
    snprintf(ud_path, sizeof(ud_path), "%sandroid/userdata.img", target_mount);
    format_size((uint64_t)get_file_size(ud_path), ud_sz, sizeof(ud_sz));
    unsigned int cur_mb = get_existing_userdata_mb(target_mount);
    unsigned int target_mb = kUserdataSizesMb[g_userdata_size_idx];
    if (target_mb > cur_mb + 16U) {
      snprintf(ud_buf, sizeof(ud_buf), "%s -> %u GB (on boot)", ud_sz, target_mb / 1024U);
      gui_draw_md3_text(596, 358, ud_buf, MD3_DARK_PRIMARY, MD3_FONT_BODY_MD);
    } else if (cur_mb + 16U < kUserdataSizesMb[NUM_USERDATA_SIZES - 1]) {
      snprintf(ud_buf, sizeof(ud_buf), "%s (Tap to expand)", ud_sz);
      gui_draw_md3_text(596, 358, ud_buf, MD3_DARK_TERTIARY, MD3_FONT_BODY_MD);
    } else {
      snprintf(ud_buf, sizeof(ud_buf), "%s (max)", ud_sz);
      gui_draw_md3_text(596, 358, ud_buf, MD3_DARK_TERTIARY, MD3_FONT_BODY_MD);
    }
  } else {
    char ud_buf[48];
    snprintf(ud_buf, sizeof(ud_buf), "%u GB (Tap to change)",
             kUserdataSizesMb[g_userdata_size_idx] / 1024U);
    gui_draw_md3_text(596, 358, ud_buf, MD3_DARK_PRIMARY, MD3_FONT_BODY_MD);
  }

  char free_str[16];
  format_size(g_mounts[g_selected_mount_idx].free_bytes, free_str, sizeof(free_str));
  gui_draw_md3_text(486, 380, "Free Space", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
  gui_draw_md3_text(596, 380, free_str, MD3_DARK_ON_SURFACE, MD3_FONT_BODY_MD);

  gui_draw_md3_text(486, 402, "Storage Role", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_LABEL_SM);
  if (!is_target_supported && g_mounts[g_selected_mount_idx].block_reason[0]) {
    gui_draw_md3_text_clipped(596, 402, 326, g_mounts[g_selected_mount_idx].block_reason, MD3_DARK_ERROR, MD3_FONT_LABEL_SM);
  } else if (strcmp(target_mount, "ux0:") == 0) {
    gui_draw_md3_text(596, 402, "SD2Vita (Recommended)", MD3_DARK_TERTIARY, MD3_FONT_BODY_MD);
  } else {
    gui_draw_md3_text(596, 402, "SD2Vita / Secondary Storage", MD3_DARK_ON_SURFACE_VARIANT, MD3_FONT_BODY_MD);
  }

  /* Bottom Action Bar */
  if (!is_target_mounted) {
    gui_draw_md3_button(r_btn1, "Mount Drive", "Mount storage partition", "X", MD3_BTN_FILLED_WARNING, pressed_btn == 1);
  } else if (!is_target_supported) {
    gui_draw_md3_button(r_btn1, "Unsupported", "Choose SD2Vita drive", "X", MD3_BTN_TONAL, pressed_btn == 1);
  } else if (is_target_low_space) {
    gui_draw_md3_button(r_btn1, "Low Space", "Need more free space", "X", MD3_BTN_FILLED_WARNING, pressed_btn == 1);
  } else if (installed && status->version_mismatch) {
    gui_draw_md3_button(r_btn1, "Update & Boot", "Sync new boot files", "X", MD3_BTN_FILLED_WARNING, pressed_btn == 1);
  } else if (installed && (!status->system_img_present || !status->vendor_img_present)) {
    gui_draw_md3_button(r_btn1, "Download OS", "Fetch system + vendor", "X", MD3_BTN_FILLED_WARNING, pressed_btn == 1);
  } else if (installed) {
    gui_draw_md3_button(r_btn1, "Boot Android", "Launch Android 8.1", "X", MD3_BTN_FILLED_PRIMARY, pressed_btn == 1);
  } else {
    gui_draw_md3_button(r_btn1, "Install Android", "Copy files to target", "X", MD3_BTN_FILLED_PRIMARY, pressed_btn == 1);
  }

  gui_draw_md3_button(r_btn2, "Debug Boot", "Verbose diagnostics", "[]", MD3_BTN_TONAL, pressed_btn == 2);
  gui_draw_md3_button(r_btn3, "Setup Wizard", "Guided install / sync", "/\\", MD3_BTN_TONAL, pressed_btn == 3);
  gui_draw_md3_button(r_btn4, "Boot Log", "Inspect diagnostics", "SEL", MD3_BTN_TONAL, pressed_btn == 4);

  gui_swap_buffers();
}

int main(int argc, char *argv[]) {
  if (gui_init() < 0) {
    return -1;
  }
  gui_touch_init();

  /* Auto-mount Sony memory card (xmc0:) if unmounted */
  mount_partition("xmc0:");

  refresh_mounts();
  load_mount_preference();
  sync_userdata_size_from_mount(g_mounts[g_selected_mount_idx].name);

  if (!g_mounts[g_selected_mount_idx].is_mounted) {
    mount_partition(g_mounts[g_selected_mount_idx].name);
    refresh_mounts();
  }

  /* If preferred drive is not supported or not mounted, fallback to first supported mounted drive */
  if (!g_mounts[g_selected_mount_idx].is_mounted || !g_mounts[g_selected_mount_idx].is_supported) {
    int found_sup = 0;
    for (size_t i = 0; i < NUM_MOUNTS; i++) {
      if (g_mounts[i].is_mounted && g_mounts[i].is_supported) {
        g_selected_mount_idx = i;
        found_sup = 1;
        break;
      }
    }
    if (!found_sup && !g_mounts[g_selected_mount_idx].is_mounted) {
      for (size_t i = 0; i < NUM_MOUNTS; i++) {
        if (g_mounts[i].is_mounted) {
          g_selected_mount_idx = i;
          break;
        }
      }
    }
  }

  GuiRect r_update = {602, 14, 166, 36};
  GuiRect r_exit   = {780, 14, 160, 36};
  GuiRect r_btn1   = {20, 446, 236, 78};
  GuiRect r_btn2   = {268, 446, 214, 78};
  GuiRect r_btn3   = {494, 446, 214, 78};
  GuiRect r_btn4   = {720, 446, 220, 78};

  int pressed_btn = 0;
  int needs_redraw = 1;
  int frame_counter = 0;

  MountFileStatus status;
  memset(&status, 0, sizeof(status));

  int is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
  if (is_target_mounted) {
    check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
  }
  int installed = are_keyfiles_present_on_mount(&status);
  int has_bundled = are_bundled_files_present();

  if (!installed && has_bundled) {
    if (run_install_wizard(1, 0)) {
      boot_linux(g_mounts[g_selected_mount_idx].name, 0);
    }
    refresh_mounts();
    is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
    memset(&status, 0, sizeof(status));
    if (is_target_mounted) {
      check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
    }
    installed = are_keyfiles_present_on_mount(&status);
    has_bundled = are_bundled_files_present();
    needs_redraw = 1;
  } else if (installed && has_bundled && status.version_mismatch) {
    if (prompt_boot_update_dialog(g_mounts[g_selected_mount_idx].name, status.installed_version)) {
      if (run_install_wizard(0, 2)) {
        boot_linux(g_mounts[g_selected_mount_idx].name, 0);
      }
      refresh_mounts();
      is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
      memset(&status, 0, sizeof(status));
      if (is_target_mounted) {
        check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
      }
      installed = are_keyfiles_present_on_mount(&status);
      has_bundled = are_bundled_files_present();
      needs_redraw = 1;
    }
  }

  while (1) {
    /* Periodic storage poll (every 120 frames / ~2 seconds) to avoid I/O stutters */
    frame_counter++;
    if (frame_counter >= 120) {
      frame_counter = 0;
      refresh_mounts();
      is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
      memset(&status, 0, sizeof(status));
      if (is_target_mounted) {
        check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
      }
      installed = are_keyfiles_present_on_mount(&status);
      has_bundled = are_bundled_files_present();
      needs_redraw = 1;
    }

    /* Redraw only when state or input changes */
    if (needs_redraw) {
      render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
      needs_redraw = 0;
    } else {
      gui_wait_vblank();
    }

    const char *target_mount = g_mounts[g_selected_mount_idx].name;

    /* Compute visible drive geometry for touch / controller navigation */
    int visible_indices[NUM_MOUNTS];
    int visible_count = 0;
    for (size_t i = 0; i < NUM_MOUNTS; i++) {
      if (g_show_all_drives || g_mounts[i].is_mounted) {
        visible_indices[visible_count++] = (int)i;
      }
    }
    if (visible_count == 0) {
      for (size_t i = 0; i < NUM_MOUNTS; i++) {
        visible_indices[visible_count++] = (int)i;
      }
    }
    int card_h = 0, card_gap = 0, y_toggle = 0, toggle_h = 0;
    compute_drive_list_metrics(visible_count, &card_h, &card_gap, &y_toggle, &toggle_h);
    GuiRect r_toggle = {DRIVE_LIST_X, y_toggle, DRIVE_LIST_W, toggle_h};

    /* ================= 2. TOUCH & CONTROLLER POLLING ================= */
    GuiTouchState ts;
    gui_touch_poll(&ts);

    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlPeekBufferPositive(0, &pad, 1);

    /* Check touch interaction */
    if (ts.just_pressed) {
      /* Update Button */
      if (gui_hit_test(&r_update, ts.x, ts.y)) {
        pressed_btn = 6;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        check_for_updates();
        refresh_mounts();
        is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
        memset(&status, 0, sizeof(status));
        if (is_target_mounted) {
          check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
        }
        installed = are_keyfiles_present_on_mount(&status);
        has_bundled = are_bundled_files_present();
        pressed_btn = 0;
        needs_redraw = 1;
        continue;
      }

      /* Exit Button */
      if (gui_hit_test(&r_exit, ts.x, ts.y)) {
        pressed_btn = 5;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        break;
      }

      /* Toggle Show All / Mounted Only */
      if (gui_hit_test(&r_toggle, ts.x, ts.y)) {
        g_show_all_drives = !g_show_all_drives;
        needs_redraw = 1;
        sceKernelDelayThread(80 * 1000);
        continue;
      }

      /* Cycle userdata.img size (create size or grow-only in-place expansion) */
      GuiRect r_ud_row = {482, 354, 444, 24};
      if (is_target_mounted &&
          g_mounts[g_selected_mount_idx].is_supported &&
          gui_hit_test(&r_ud_row, ts.x, ts.y)) {
        if (!status.userdata_img_present) {
          set_userdata_size_idx(target_mount, g_userdata_size_idx + 1);
        } else {
          unsigned int cur_mb = get_existing_userdata_mb(target_mount);
          int next_idx = -1;
          for (int k = g_userdata_size_idx + 1; k < NUM_USERDATA_SIZES; k++) {
            if (kUserdataSizesMb[k] > cur_mb + 16U) {
              next_idx = k;
              break;
            }
          }
          if (next_idx >= 0) {
            set_userdata_size_idx(target_mount, next_idx);
          } else {
            int base_idx = 0;
            for (int k = 0; k < NUM_USERDATA_SIZES; k++) {
              if (kUserdataSizesMb[k] <= cur_mb + 16U) {
                base_idx = k;
              }
            }
            g_userdata_size_idx = base_idx;
            save_configured_userdata_mb(target_mount, cur_mb > 0U ? cur_mb : kUserdataSizesMb[base_idx]);
          }
        }
        needs_redraw = 1;
        sceKernelDelayThread(120 * 1000);
        continue;
      }

      /* Partition selection touch */
      for (int v = 0; v < visible_count; v++) {
        int i = visible_indices[v];
        GuiRect r_card = {DRIVE_LIST_X, DRIVE_LIST_Y + v * (card_h + card_gap), DRIVE_LIST_W, card_h};
        if (gui_hit_test(&r_card, ts.x, ts.y)) {
          if (g_selected_mount_idx != i) {
            g_selected_mount_idx = i;
            save_mount_preference(g_mounts[g_selected_mount_idx].name);
            is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
            memset(&status, 0, sizeof(status));
            if (is_target_mounted) {
              check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
            }
            installed = are_keyfiles_present_on_mount(&status);
            needs_redraw = 1;
          }
          break;
        }
      }

      /* Primary Action Button */
      if (gui_hit_test(&r_btn1, ts.x, ts.y)) {
        pressed_btn = 1;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        if (!is_target_mounted) {
          mount_partition_interactive(target_mount);
        } else if (!g_mounts[g_selected_mount_idx].is_supported) {
          check_storage_ready_or_modal(g_selected_mount_idx, 0);
        } else if (installed && has_bundled && status.version_mismatch) {
          if (prompt_boot_update_dialog(target_mount, status.installed_version)) {
            if (run_install_wizard(0, 2)) {
              boot_linux(g_mounts[g_selected_mount_idx].name, 0);
            }
          } else {
            boot_linux(target_mount, 0);
          }
        } else if (installed && (!status.system_img_present || !status.vendor_img_present)) {
          if (check_storage_ready_or_modal(g_selected_mount_idx, 0)) {
            download_android_images(target_mount);
          }
        } else if (installed) {
          boot_linux(target_mount, 0);
        } else if (has_bundled) {
          if (run_install_wizard(0, 0)) {
            boot_linux(g_mounts[g_selected_mount_idx].name, 0);
          }
        }
        refresh_mounts();
        is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
        memset(&status, 0, sizeof(status));
        if (is_target_mounted) {
          check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
        }
        installed = are_keyfiles_present_on_mount(&status);
        has_bundled = are_bundled_files_present();
        pressed_btn = 0;
        needs_redraw = 1;
        continue;
      }

      /* Debug Boot Button */
      if (gui_hit_test(&r_btn2, ts.x, ts.y)) {
        pressed_btn = 2;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        boot_linux(target_mount, 1);
        refresh_mounts();
        is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
        memset(&status, 0, sizeof(status));
        if (is_target_mounted) {
          check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
        }
        installed = are_keyfiles_present_on_mount(&status);
        has_bundled = are_bundled_files_present();
        pressed_btn = 0;
        needs_redraw = 1;
        continue;
      }

      /* Setup Wizard / Copy Button */
      if (gui_hit_test(&r_btn3, ts.x, ts.y)) {
        pressed_btn = 3;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        if (has_bundled) {
          if (run_install_wizard(0, 0)) {
            boot_linux(g_mounts[g_selected_mount_idx].name, 0);
          }
        } else {
          copy_boot_files_to_mount(target_mount);
        }
        refresh_mounts();
        is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
        memset(&status, 0, sizeof(status));
        if (is_target_mounted) {
          check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
        }
        installed = are_keyfiles_present_on_mount(&status);
        has_bundled = are_bundled_files_present();
        pressed_btn = 0;
        needs_redraw = 1;
        continue;
      }

      /* View Logs Button */
      if (gui_hit_test(&r_btn4, ts.x, ts.y)) {
        pressed_btn = 4;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        view_boot_log();
        pressed_btn = 0;
        needs_redraw = 1;
        continue;
      }
    }

    /* Check Gamepad button shortcuts */
    if (pad.buttons) {
      if (pad.buttons & (SCE_CTRL_UP | SCE_CTRL_LEFT)) {
        int cur_pos = 0;
        for (int v = 0; v < visible_count; v++) {
          if (visible_indices[v] == g_selected_mount_idx) {
            cur_pos = v;
            break;
          }
        }
        cur_pos = (cur_pos + visible_count - 1) % visible_count;
        g_selected_mount_idx = visible_indices[cur_pos];
        save_mount_preference(g_mounts[g_selected_mount_idx].name);
        is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
        memset(&status, 0, sizeof(status));
        if (is_target_mounted) {
          check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
        }
        installed = are_keyfiles_present_on_mount(&status);
        needs_redraw = 1;
        sceKernelDelayThread(150 * 1000);
        continue;
      } else if (pad.buttons & (SCE_CTRL_DOWN | SCE_CTRL_RIGHT | SCE_CTRL_RTRIGGER | SCE_CTRL_R1)) {
        int cur_pos = 0;
        for (int v = 0; v < visible_count; v++) {
          if (visible_indices[v] == g_selected_mount_idx) {
            cur_pos = v;
            break;
          }
        }
        cur_pos = (cur_pos + 1) % visible_count;
        g_selected_mount_idx = visible_indices[cur_pos];
        save_mount_preference(g_mounts[g_selected_mount_idx].name);
        is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
        memset(&status, 0, sizeof(status));
        if (is_target_mounted) {
          check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
        }
        installed = are_keyfiles_present_on_mount(&status);
        needs_redraw = 1;
        sceKernelDelayThread(150 * 1000);
        continue;
      } else if (pad.buttons & (SCE_CTRL_LTRIGGER | SCE_CTRL_L1)) {
        pressed_btn = 6;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        check_for_updates();
        refresh_mounts();
        is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
        memset(&status, 0, sizeof(status));
        if (is_target_mounted) {
          check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
        }
        installed = are_keyfiles_present_on_mount(&status);
        has_bundled = are_bundled_files_present();
        pressed_btn = 0;
        needs_redraw = 1;
        continue;
      } else if (pad.buttons & SCE_CTRL_START) {
        break;
      } else if (pad.buttons & SCE_CTRL_SELECT) {
        pressed_btn = 4;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        view_boot_log();
        pressed_btn = 0;
        needs_redraw = 1;
        continue;
      } else if (pad.buttons & SCE_CTRL_CROSS) {
        pressed_btn = 1;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        if (!is_target_mounted) {
          mount_partition_interactive(target_mount);
        } else if (!g_mounts[g_selected_mount_idx].is_supported) {
          check_storage_ready_or_modal(g_selected_mount_idx, 0);
        } else if (installed && has_bundled && status.version_mismatch) {
          if (prompt_boot_update_dialog(target_mount, status.installed_version)) {
            if (run_install_wizard(0, 2)) {
              boot_linux(g_mounts[g_selected_mount_idx].name, 0);
            }
          } else {
            boot_linux(target_mount, 0);
          }
        } else if (installed && (!status.system_img_present || !status.vendor_img_present)) {
          if (check_storage_ready_or_modal(g_selected_mount_idx, 0)) {
            download_android_images(target_mount);
          }
        } else if (installed) {
          boot_linux(target_mount, 0);
        } else if (has_bundled) {
          if (run_install_wizard(0, 0)) {
            boot_linux(g_mounts[g_selected_mount_idx].name, 0);
          }
        }
        refresh_mounts();
        is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
        memset(&status, 0, sizeof(status));
        if (is_target_mounted) {
          check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
        }
        installed = are_keyfiles_present_on_mount(&status);
        has_bundled = are_bundled_files_present();
        pressed_btn = 0;
        needs_redraw = 1;
        continue;
      } else if (pad.buttons & SCE_CTRL_SQUARE) {
        pressed_btn = 2;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        boot_linux(target_mount, 1);
        refresh_mounts();
        is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
        memset(&status, 0, sizeof(status));
        if (is_target_mounted) {
          check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
        }
        installed = are_keyfiles_present_on_mount(&status);
        has_bundled = are_bundled_files_present();
        pressed_btn = 0;
        needs_redraw = 1;
        continue;
      } else if (pad.buttons & SCE_CTRL_TRIANGLE) {
        pressed_btn = 3;
        render_main_ui(&status, installed, has_bundled, pressed_btn, &r_update, &r_exit, &r_btn1, &r_btn2, &r_btn3, &r_btn4);
        sceKernelDelayThread(80 * 1000);
        if (has_bundled) {
          if (run_install_wizard(0, 0)) {
            boot_linux(g_mounts[g_selected_mount_idx].name, 0);
          }
        } else {
          copy_boot_files_to_mount(target_mount);
        }
        refresh_mounts();
        is_target_mounted = g_mounts[g_selected_mount_idx].is_mounted;
        memset(&status, 0, sizeof(status));
        if (is_target_mounted) {
          check_mount_files(g_mounts[g_selected_mount_idx].name, &status);
        }
        installed = are_keyfiles_present_on_mount(&status);
        has_bundled = are_bundled_files_present();
        pressed_btn = 0;
        needs_redraw = 1;
        continue;
      }
    }
  }

  return 0;
}
