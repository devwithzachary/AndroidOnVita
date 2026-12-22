#ifndef UPDATER_H
#define UPDATER_H

#include <stdint.h>

/* Current application release version */
#define CURRENT_APP_VERSION "v0.2.0-ALPHA6"
#define DEFAULT_USERDATA_MB 3072U

/* GitHub Repository Release Endpoints */
#define GITHUB_RELEASES_API "https://api.github.com/repos/devwithzachary/AndroidOnVita/releases/latest"
#define GITHUB_FALLBACK_VPK_URL "https://github.com/devwithzachary/AndroidOnVita/releases/latest/download/AndroidOnVita.vpk"
#define GITHUB_RELEASE_ASSET_BASE "https://github.com/devwithzachary/AndroidOnVita/releases/latest/download"

/* Target VPK destination path for VitaShell */
#define UPDATE_TARGET_DIR "ux0:data"
#define UPDATE_TARGET_VPK "ux0:data/AndroidOnVita.vpk"
#define UPDATE_TEMP_VPK   "ux0:data/AndroidOnVita.vpk.tmp"

/* Checks for GitHub releases, displays visual progress modals, and downloads updates */
void check_for_updates(void);

/* Downloads missing system.img and vendor.img into <mount>android/ with resume and SHA-256 verification */
int download_android_images(const char *mount);

/* Reads/writes configured userdata.img size (MB) for first-boot creation */
unsigned int get_configured_userdata_mb(const char *mount);
void save_configured_userdata_mb(const char *mount, unsigned int mb);

#endif /* UPDATER_H */
