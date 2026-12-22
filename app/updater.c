#include "updater.h"
#include "gui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>
#include <openssl/sha.h>

#include <psp2/kernel/processmgr.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/io/devctl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/sysmodule.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/net/http.h>

/* Memory buffer for HTTP JSON responses */
typedef struct {
    char *data;
    size_t size;
    size_t capacity;
} MemoryBuffer;

/* Context for streaming file downloads */
typedef struct {
    SceUID fd;
    curl_off_t total_bytes;
    curl_off_t current_bytes;
    curl_off_t resume_offset;
    uint64_t last_draw_tick;
    int is_cancelled;
    const char *tag_name;
    const char *modal_title;
    const char *dest_label;
} DownloadContext;

static int s_net_initialized = 0;
static void *s_net_memory_pool = NULL;

/* Network subsystem initialization */
static int net_subsystem_init(void) {
    if (s_net_initialized) {
        return 0;
    }

    /* Load network kernel modules */
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    sceSysmoduleLoadModule(SCE_SYSMODULE_HTTP);

    int pool_size = 4 * 1024 * 1024;
    s_net_memory_pool = malloc(pool_size);
    if (!s_net_memory_pool) {
        return -1;
    }

    SceNetInitParam net_param;
    memset(&net_param, 0, sizeof(net_param));
    net_param.memory = s_net_memory_pool;
    net_param.size = pool_size;
    net_param.flags = 0;

    int ret = sceNetInit(&net_param);
    if (ret < 0 && ret != 0x80410101) {
        free(s_net_memory_pool);
        s_net_memory_pool = NULL;
        return ret;
    }

    ret = sceNetCtlInit();
    if (ret < 0 && ret != 0x80410101) {
        /* Continue even if already initialized */
    }

    sceHttpInit(2 * 1024 * 1024);
    curl_global_init(CURL_GLOBAL_ALL);

    s_net_initialized = 1;
    return 0;
}

/* Network subsystem shutdown */
static void net_subsystem_term(void) {
    if (!s_net_initialized) {
        return;
    }

    curl_global_cleanup();
    sceHttpTerm();
    sceNetCtlTerm();
    sceNetTerm();

    if (s_net_memory_pool) {
        free(s_net_memory_pool);
        s_net_memory_pool = NULL;
    }

    sceSysmoduleUnloadModule(SCE_SYSMODULE_HTTP);
    sceSysmoduleUnloadModule(SCE_SYSMODULE_NET);

    s_net_initialized = 0;
}

/* Check if Vita has an active network connection */
static int is_network_online(void) {
    int state = 0;
    int ret = sceNetCtlInetGetState(&state);
    if (ret >= 0 && state == SCE_NETCTL_STATE_CONNECTED) {
        return 1;
    }
    return 0;
}

/* Memory buffer write callback for cURL */
static size_t mem_write_cb(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsize = size * nmemb;
    MemoryBuffer *mem = (MemoryBuffer *)userp;

    if (mem->size + realsize + 1 > mem->capacity) {
        size_t new_cap = (mem->capacity == 0) ? 16384 : mem->capacity * 2;
        while (mem->size + realsize + 1 > new_cap) {
            new_cap *= 2;
        }
        char *ptr = (char *)realloc(mem->data, new_cap);
        if (!ptr) {
            return 0;
        }
        mem->data = ptr;
        mem->capacity = new_cap;
    }

    memcpy(&(mem->data[mem->size]), contents, realsize);
    mem->size += realsize;
    mem->data[mem->size] = 0;

    return realsize;
}

/* Disk file write callback for streaming downloads */
static size_t file_write_cb(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t bytes = size * nmemb;
    DownloadContext *ctx = (DownloadContext *)userp;

    if (ctx->fd >= 0) {
        int written = sceIoWrite(ctx->fd, contents, bytes);
        if (written < 0 || (size_t)written != bytes) {
            return 0;
        }
        ctx->current_bytes += written;
        return (size_t)written;
    }
    return 0;
}

/* Transfer progress and cancellation check callback */
static int xfer_progress_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    (void)ultotal;
    (void)ulnow;
    DownloadContext *ctx = (DownloadContext *)clientp;

    /* Check for user cancellation via Circle button or Touch */
    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlPeekBufferPositive(0, &pad, 1);

    GuiTouchState ts;
    gui_touch_poll(&ts);

    if ((pad.buttons & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) || ts.just_pressed) {
        ctx->is_cancelled = 1;
        return 1; /* Aborts cURL transfer immediately */
    }

    /* Redraw modal at ~30 FPS intervals */
    uint64_t now = sceKernelGetProcessTimeWide();
    if (now - ctx->last_draw_tick > 33000 || dlnow == dltotal) {
        ctx->last_draw_tick = now;

        float progress = 0.0f;
        char status_buf[128];
        curl_off_t eff_now = dlnow + ctx->resume_offset;
        curl_off_t eff_total = (dltotal > 0) ? (dltotal + ctx->resume_offset) : 0;

        if (eff_total > 0) {
            progress = (float)eff_now / (float)eff_total;
            snprintf(status_buf, sizeof(status_buf), "%.1f MB / %.1f MB (%d%%)",
                     (float)eff_now / (1024.0f * 1024.0f),
                     (float)eff_total / (1024.0f * 1024.0f),
                     (int)(progress * 100.0f));
        } else {
            snprintf(status_buf, sizeof(status_buf), "Downloaded: %.1f MB", (float)eff_now / (1024.0f * 1024.0f));
        }

        const char *title = ctx->modal_title ? ctx->modal_title : "DOWNLOADING UPDATE";
        const char *dest = ctx->dest_label ? ctx->dest_label : "AndroidOnVita.vpk -> " UPDATE_TARGET_DIR;
        gui_draw_progress_modal(title, dest, progress, status_buf, "PRESS CIRCLE OR TAP TO CANCEL");
    }

    return 0;
}

/* Simple JSON string extractor */
static int parse_json_string(const char *json, const char *key, char *out, size_t out_len) {
    char search_pattern[64];
    snprintf(search_pattern, sizeof(search_pattern), "\"%s\":", key);

    const char *pos = strstr(json, search_pattern);
    if (!pos) {
        return -1;
    }

    pos += strlen(search_pattern);
    while (*pos == ' ' || *pos == '\t' || *pos == '\r' || *pos == '\n') {
        pos++;
    }

    if (*pos != '\"') {
        return -1;
    }
    pos++;

    size_t idx = 0;
    while (*pos && *pos != '\"' && idx < out_len - 1) {
        if (*pos == '\\' && *(pos + 1)) {
            pos++;
        }
        out[idx++] = *pos++;
    }
    out[idx] = '\0';

    return (idx > 0) ? 0 : -1;
}

/* Find direct download URL for AndroidOnVita.vpk in GitHub release JSON */
static int find_vpk_asset_url(const char *json, char *url_out, size_t url_out_len) {
    const char *pos = json;

    while ((pos = strstr(pos, "\"browser_download_url\":")) != NULL) {
        pos += strlen("\"browser_download_url\":");
        while (*pos == ' ' || *pos == '\t') {
            pos++;
        }

        if (*pos == '\"') {
            pos++;
            const char *end = strchr(pos, '\"');
            if (end) {
                size_t len = end - pos;
                if (strstr(pos, ".vpk") != NULL && strstr(pos, ".vpk") < end) {
                    if (len >= url_out_len) {
                        len = url_out_len - 1;
                    }
                    strncpy(url_out, pos, len);
                    url_out[len] = '\0';
                    return 0;
                }
            }
        }
    }

    return -1;
}

/* Parse a version string like "v1.6.0" or "1.5.0" into major, minor, patch */
static int parse_version(const char *ver, int *major, int *minor, int *patch) {
    if (!ver || !*ver) {
        return -1;
    }
    if (*ver == 'v' || *ver == 'V') {
        ver++;
    }
    int maj = 0, min = 0, pat = 0;
    int parsed = sscanf(ver, "%d.%d.%d", &maj, &min, &pat);
    if (parsed < 2) {
        return -1;
    }
    *major = maj;
    *minor = min;
    *patch = (parsed >= 3) ? pat : 0;
    return 0;
}

/* Returns > 0 if latest > current, 0 if equal, < 0 if latest < current */
static int compare_versions(const char *latest, const char *current) {
    int l_maj = 0, l_min = 0, l_pat = 0;
    int c_maj = 0, c_min = 0, c_pat = 0;

    if (parse_version(latest, &l_maj, &l_min, &l_pat) < 0 ||
        parse_version(current, &c_maj, &c_min, &c_pat) < 0) {
        return (strcmp(latest, current) == 0) ? 0 : 1;
    }

    if (l_maj != c_maj) return (l_maj > c_maj) ? 1 : -1;
    if (l_min != c_min) return (l_min > c_min) ? 1 : -1;
    if (l_pat != c_pat) return (l_pat > c_pat) ? 1 : -1;

    /* Handle pre-release tags such as -BETA1 vs final release */
    const char *l_pre = strchr(latest, '-');
    const char *c_pre = strchr(current, '-');
    if (!l_pre && c_pre) return 1;  /* Final release is newer than beta */
    if (l_pre && !c_pre) return -1; /* Final release installed is newer than beta */
    if (l_pre && c_pre) {
        int cmp = strcmp(l_pre, c_pre);
        return (cmp > 0) ? 1 : ((cmp < 0) ? -1 : 0);
    }
    return 0;
}

/* Check GitHub for new releases and handle download */
void check_for_updates(void) {
    gui_draw_progress_modal("CHECKING FOR UPDATES", "Initializing network...", 0.15f, "Connecting to network stack...", NULL);

    if (net_subsystem_init() < 0) {
        gui_draw_progress_modal("NETWORK ERROR", NULL, 0.0f, "Failed to initialize VitaOS network stack.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        return;
    }

    if (!is_network_online()) {
        gui_draw_progress_modal("WI-FI DISCONNECTED", NULL, 0.0f, "Please connect to Wi-Fi in VitaOS Settings and try again.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        net_subsystem_term();
        return;
    }

    gui_draw_progress_modal("CHECKING FOR UPDATES", "Querying GitHub API...", 0.40f, "Fetching latest release information...", NULL);

    MemoryBuffer resp;
    resp.data = (char *)malloc(16384);
    resp.size = 0;
    resp.capacity = 16384;
    if (resp.data) {
        resp.data[0] = '\0';
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        free(resp.data);
        gui_draw_progress_modal("UPDATE ERROR", NULL, 0.0f, "Failed to initialize cURL engine.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE);
        net_subsystem_term();
        return;
    }

    /* Configure GitHub Releases API Request */
    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Accept: application/vnd.github.v3+json");
    headers = curl_slist_append(headers, "User-Agent: AndroidOnVita-Installer/1.6.0 (PlayStation Vita)");

    curl_easy_setopt(curl, CURLOPT_URL, GITHUB_RELEASES_API);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&resp);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "AndroidOnVita-Installer/1.6.0 (PlayStation Vita)");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    char latest_tag[64] = {0};
    char release_name[128] = {0};
    char download_url[512] = {0};

    int api_success = 0;

    if (res == CURLE_OK && http_code == 200 && resp.data) {
        if (parse_json_string(resp.data, "tag_name", latest_tag, sizeof(latest_tag)) == 0) {
            parse_json_string(resp.data, "name", release_name, sizeof(release_name));
            if (find_vpk_asset_url(resp.data, download_url, sizeof(download_url)) == 0) {
                api_success = 1;
            }
        }
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    free(resp.data);

    /* If API is rate-limited or fails, fallback to direct GitHub releases URL */
    if (!api_success) {
        if (res == CURLE_OK && http_code == 403) {
            /* GitHub API rate limit reached, offer direct download */
            strncpy(latest_tag, "Latest Release", sizeof(latest_tag) - 1);
            strncpy(download_url, GITHUB_FALLBACK_VPK_URL, sizeof(download_url) - 1);
            api_success = 1;
        } else {
            gui_draw_progress_modal("CHECK FAILED", "Could not reach GitHub Releases.", 0.0f, "Please verify your Wi-Fi internet connection.", "TAP SCREEN OR PRESS CROSS TO RETURN");
            sceKernelDelayThread(400 * 1000);
            gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
            net_subsystem_term();
            return;
        }
    }

    /* Check if already on latest or newer version */
    int cmp = compare_versions(latest_tag, CURRENT_APP_VERSION);
    if (cmp <= 0) {
        char msg[128];
        char sub[128];
        if (cmp < 0) {
            snprintf(msg, sizeof(msg), "Installed (%s) is newer than GitHub (%s).", CURRENT_APP_VERSION, latest_tag);
            snprintf(sub, sizeof(sub), "You are running a pre-release or development build.");
        } else {
            snprintf(msg, sizeof(msg), "You have the latest version installed (%s).", CURRENT_APP_VERSION);
            snprintf(sub, sizeof(sub), "No newer release available on GitHub.");
        }
        gui_draw_progress_modal("UP TO DATE", msg, 1.0f, sub, "PRESS CROSS TO RE-DOWNLOAD | CIRCLE TO RETURN");

        uint32_t btn = gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        if (btn & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
            net_subsystem_term();
            return;
        }
    } else {
        /* Newer version available prompt */
        char update_msg[128];
        snprintf(update_msg, sizeof(update_msg), "Available: %s  |  Current: %s", latest_tag, CURRENT_APP_VERSION);

        gui_draw_progress_modal("NEW UPDATE AVAILABLE!", update_msg, 0.0f, "Download the latest AndroidOnVita.vpk to ux0:data/?", "PRESS CROSS TO DOWNLOAD | CIRCLE TO CANCEL");

        uint32_t btn = gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        if (btn & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
            net_subsystem_term();
            return;
        }
    }

    /* Proceed to download update VPK */
    sceIoMkdir(UPDATE_TARGET_DIR, 0777);

    SceUID out_fd = sceIoOpen(UPDATE_TEMP_VPK, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (out_fd < 0) {
        gui_draw_progress_modal("STORAGE ERROR", NULL, 0.0f, "Could not open ux0:data/ for writing.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE);
        net_subsystem_term();
        return;
    }

    DownloadContext dl_ctx;
    memset(&dl_ctx, 0, sizeof(dl_ctx));
    dl_ctx.fd = out_fd;
    dl_ctx.tag_name = latest_tag;
    dl_ctx.modal_title = "DOWNLOADING UPDATE";
    dl_ctx.dest_label = "AndroidOnVita.vpk -> " UPDATE_TARGET_DIR;

    curl = curl_easy_init();
    if (!curl) {
        sceIoClose(out_fd);
        sceIoRemove(UPDATE_TEMP_VPK);
        gui_draw_progress_modal("DOWNLOAD ERROR", NULL, 0.0f, "Failed to initialize download transfer.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE);
        net_subsystem_term();
        return;
    }

    gui_draw_progress_modal("STARTING DOWNLOAD", "Connecting to GitHub Releases CDN...", 0.0f, "Preparing file stream...", "PRESS CIRCLE TO CANCEL");

    curl_easy_setopt(curl, CURLOPT_URL, download_url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (PlayStation Vita 3.60) AppleWebKit/537.73");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&dl_ctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xfer_progress_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, (void *)&dl_ctx);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);

    res = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);
    sceIoClose(out_fd);

    if (dl_ctx.is_cancelled) {
        sceIoRemove(UPDATE_TEMP_VPK);
        gui_draw_progress_modal("DOWNLOAD CANCELLED", NULL, 0.0f, "Update download was cancelled by user.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(500 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
    } else if (res == CURLE_OK && (http_code == 200 || http_code == 302) && dl_ctx.current_bytes > 1024 * 1024) {
        /* Rename temporary file to target VPK */
        sceIoRemove(UPDATE_TARGET_VPK);
        sceIoRename(UPDATE_TEMP_VPK, UPDATE_TARGET_VPK);

        char complete_msg[128];
        snprintf(complete_msg, sizeof(complete_msg), "Saved to %s (%.1f MB)", UPDATE_TARGET_VPK, (float)dl_ctx.current_bytes / (1024.0f * 1024.0f));

        gui_draw_progress_modal("UPDATE DOWNLOAD COMPLETE!", complete_msg, 1.0f, "Install with VitaShell to apply the new version.", "TAP SCREEN OR PRESS CROSS TO FINISH");
        sceKernelDelayThread(600 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
    } else {
        sceIoRemove(UPDATE_TEMP_VPK);
        char err_msg[128];
        snprintf(err_msg, sizeof(err_msg), "Download failed: %s (HTTP %ld)", curl_easy_strerror(res), http_code);
        gui_draw_progress_modal("DOWNLOAD FAILED", err_msg, 0.0f, "Please check connection and try again.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(500 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
    }

    net_subsystem_term();
}

static int read_mb_cfg_file(const char *path, unsigned int *out_mb) {
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) {
        return -1;
    }
    char buf[32];
    memset(buf, 0, sizeof(buf));
    int n = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    if (n <= 0) {
        return -1;
    }
    long val = strtol(buf, NULL, 10);
    if (val >= 1024L && val <= 16384L) {
        *out_mb = (unsigned int)val;
        return 0;
    }
    return -1;
}

unsigned int get_configured_userdata_mb(const char *mount) {
    unsigned int mb = DEFAULT_USERDATA_MB;
    char path[160];

    if (mount && mount[0]) {
        snprintf(path, sizeof(path), "%sandroid/userdata_mb.cfg", mount);
        if (read_mb_cfg_file(path, &mb) == 0) {
            return mb;
        }
    }
    if (read_mb_cfg_file("ux0:data/AndroidOnVita/userdata_mb.cfg", &mb) == 0) {
        return mb;
    }
    return DEFAULT_USERDATA_MB;
}

void save_configured_userdata_mb(const char *mount, unsigned int mb) {
    char buf[32];
    int len;

    if (mb < 1024U) mb = 1024U;
    if (mb > 16384U) mb = 16384U;
    len = snprintf(buf, sizeof(buf), "%u\n", mb);
    if (len <= 0) {
        return;
    }

    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/AndroidOnVita", 0777);
    SceUID fd = sceIoOpen("ux0:data/AndroidOnVita/userdata_mb.cfg",
                          SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, buf, (SceSize)len);
        sceIoClose(fd);
    }

    if (mount && mount[0]) {
        char dir_path[128];
        char cfg_path[160];
        snprintf(dir_path, sizeof(dir_path), "%sandroid", mount);
        sceIoMkdir(dir_path, 0777);
        snprintf(cfg_path, sizeof(cfg_path), "%sandroid/userdata_mb.cfg", mount);
        fd = sceIoOpen(cfg_path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        if (fd >= 0) {
            sceIoWrite(fd, buf, (SceSize)len);
            sceIoClose(fd);
        }
    }
}

static int fetch_expected_sha256(const char *sha_url, char out_hex[65]) {
    MemoryBuffer mem;
    memset(&mem, 0, sizeof(mem));

    CURL *curl = curl_easy_init();
    if (!curl) {
        return -1;
    }

    curl_easy_setopt(curl, CURLOPT_URL, sha_url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (PlayStation Vita 3.60) AppleWebKit/537.73");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&mem);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    int ok = 0;
    if (res == CURLE_OK && http_code == 200 && mem.data && mem.size >= 64) {
        ok = 1;
        for (int i = 0; i < 64; i++) {
            unsigned char c = (unsigned char)mem.data[i];
            if (!isxdigit(c)) {
                ok = 0;
                break;
            }
            out_hex[i] = (char)tolower(c);
        }
        if (ok) {
            out_hex[64] = '\0';
        }
    }

    free(mem.data);
    return ok ? 0 : -1;
}

static int compute_file_sha256(const char *path, const char *label, char out_hex[65]) {
    SceIoStat st;
    memset(&st, 0, sizeof(st));
    if (sceIoGetstat(path, &st) < 0 || st.st_size <= 0) {
        return -1;
    }

    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) {
        return -1;
    }

    const size_t buf_sz = 256U * 1024U;
    unsigned char *buf = (unsigned char *)malloc(buf_sz);
    if (!buf) {
        sceIoClose(fd);
        return -1;
    }

    SHA256_CTX sha_ctx;
    SHA256_Init(&sha_ctx);

    uint64_t total = (uint64_t)st.st_size;
    uint64_t done = 0;
    uint64_t next_ui = 0;
    int read_err = 0;

    for (;;) {
        int n = sceIoRead(fd, buf, buf_sz);
        if (n < 0) {
            read_err = 1;
            break;
        }
        if (n == 0) {
            break;
        }
        SHA256_Update(&sha_ctx, buf, (size_t)n);
        done += (uint64_t)n;
        if (done >= next_ui || done == total) {
            float pct = (total > 0) ? ((float)done / (float)total) : 0.0f;
            char msg[96];
            snprintf(msg, sizeof(msg), "Verifying integrity... %u / %u MB",
                     (unsigned int)(done / (1024ULL * 1024ULL)),
                     (unsigned int)(total / (1024ULL * 1024ULL)));
            gui_draw_progress_modal("VERIFYING SHA-256", label, pct, msg, NULL);
            next_ui = done + (4ULL * 1024ULL * 1024ULL);
        }
    }

    free(buf);
    sceIoClose(fd);

    if (read_err) {
        return -1;
    }

    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256_Final(digest, &sha_ctx);
    static const char kHex[] = "0123456789abcdef";
    for (int i = 0; i < SHA256_DIGEST_LENGTH; i++) {
        out_hex[i * 2]     = kHex[(digest[i] >> 4) & 0x0F];
        out_hex[i * 2 + 1] = kHex[digest[i] & 0x0F];
    }
    out_hex[64] = '\0';
    return 0;
}

static int download_single_image(const char *url, const char *dst_path, const char *label) {
    char tmp_path[192];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", dst_path);

    SceIoStat st;
    memset(&st, 0, sizeof(st));
    curl_off_t resume_from = 0;
    int open_flags = SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC;
    if (sceIoGetstat(tmp_path, &st) >= 0 && st.st_size > 0) {
        resume_from = (curl_off_t)st.st_size;
        open_flags = SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND;
    }

    SceUID out_fd = sceIoOpen(tmp_path, open_flags, 0777);
    if (out_fd < 0) {
        gui_draw_progress_modal("STORAGE ERROR", dst_path, 0.0f, "Could not open target storage for writing.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        return -1;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        sceIoClose(out_fd);
        gui_draw_progress_modal("DOWNLOAD ERROR", label, 0.0f, "Failed to initialize cURL transfer.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        return -1;
    }

    DownloadContext dl_ctx;
    memset(&dl_ctx, 0, sizeof(dl_ctx));
    dl_ctx.fd = out_fd;
    dl_ctx.resume_offset = resume_from;
    dl_ctx.current_bytes = resume_from;
    dl_ctx.modal_title = "DOWNLOADING ANDROID OS";
    dl_ctx.dest_label = label;

    gui_draw_progress_modal("DOWNLOADING ANDROID OS", label, 0.0f, "Connecting to GitHub Releases CDN...", "PRESS CIRCLE OR TAP TO CANCEL");

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (PlayStation Vita 3.60) AppleWebKit/537.73");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&dl_ctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xfer_progress_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, (void *)&dl_ctx);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    if (resume_from > 0) {
        curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, resume_from);
    }

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);
    sceIoClose(out_fd);

    if (dl_ctx.is_cancelled) {
        gui_draw_progress_modal("DOWNLOAD PAUSED", label, 0.0f, "Partial download kept for resume.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        return -1;
    }

    if (res == CURLE_OK && (http_code == 200 || http_code == 206 || http_code == 302) && dl_ctx.current_bytes > 1024 * 1024) {
        char sha_url[280];
        char expected_hex[65];
        char actual_hex[65];
        snprintf(sha_url, sizeof(sha_url), "%s.sha256", url);
        gui_draw_progress_modal("VERIFYING SHA-256", label, 0.0f, "Fetching SHA-256 checksum...", NULL);
        if (fetch_expected_sha256(sha_url, expected_hex) == 0) {
            if (compute_file_sha256(tmp_path, label, actual_hex) != 0 ||
                strcmp(expected_hex, actual_hex) != 0) {
                sceIoRemove(tmp_path);
                gui_draw_progress_modal("CHECKSUM MISMATCH", label, 0.0f,
                                        "Downloaded file failed SHA-256 verification. Deleted; please retry.",
                                        "TAP SCREEN OR PRESS CROSS TO RETURN");
                sceKernelDelayThread(400 * 1000);
                gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
                return -1;
            }
            char sha_dst[192];
            snprintf(sha_dst, sizeof(sha_dst), "%s.sha256", dst_path);
            SceUID sfd = sceIoOpen(sha_dst, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
            if (sfd >= 0) {
                const char *base = strrchr(dst_path, '/');
                base = base ? (base + 1) : dst_path;
                char line[160];
                int llen = snprintf(line, sizeof(line), "%s  %s\n", expected_hex, base);
                if (llen > 0) {
                    sceIoWrite(sfd, line, (SceSize)llen);
                }
                sceIoClose(sfd);
            }
        }
        sceIoRemove(dst_path);
        sceIoRename(tmp_path, dst_path);
        return 0;
    }

    if (res == CURLE_WRITE_ERROR) {
        sceIoRemove(tmp_path);
        gui_draw_progress_modal("STORAGE FULL / WRITE ERROR", label, 0.0f, "Free up space on SD2Vita and retry.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        return -1;
    }

    char err_msg[128];
    snprintf(err_msg, sizeof(err_msg), "Download failed: %s (HTTP %ld)", curl_easy_strerror(res), http_code);
    gui_draw_progress_modal("DOWNLOAD FAILED", label, 0.0f, err_msg, "TAP SCREEN OR PRESS CROSS TO RETURN");
    sceKernelDelayThread(400 * 1000);
    gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
    return -1;
}

int download_android_images(const char *mount) {
    static const char *const kImages[2] = {"vendor.img", "system.img"};
    char dir_path[128];
    char check_path[160];
    SceIoStat check_st;
    snprintf(dir_path, sizeof(dir_path), "%sandroid", mount);

    /* Compute remaining space required before initializing network or writing */
    uint64_t req_bytes = 256ULL * 1024ULL * 1024ULL;
    snprintf(check_path, sizeof(check_path), "%sandroid/system.img", mount);
    memset(&check_st, 0, sizeof(check_st));
    if (sceIoGetstat(check_path, &check_st) < 0 || check_st.st_size < (100LL * 1024LL * 1024LL)) {
        req_bytes += 550ULL * 1024ULL * 1024ULL;
    }
    snprintf(check_path, sizeof(check_path), "%sandroid/vendor.img", mount);
    memset(&check_st, 0, sizeof(check_st));
    if (sceIoGetstat(check_path, &check_st) < 0 || check_st.st_size < (1LL * 1024LL * 1024LL)) {
        req_bytes += 16ULL * 1024ULL * 1024ULL;
    }
    snprintf(check_path, sizeof(check_path), "%sandroid/userdata.img", mount);
    memset(&check_st, 0, sizeof(check_st));
    if (sceIoGetstat(check_path, &check_st) < 0 || check_st.st_size < (256LL * 1024LL * 1024LL)) {
        req_bytes += (uint64_t)get_configured_userdata_mb(mount) * 1024ULL * 1024ULL;
    }
    snprintf(check_path, sizeof(check_path), "%sandroid/cache.img", mount);
    memset(&check_st, 0, sizeof(check_st));
    if (sceIoGetstat(check_path, &check_st) < 0 || check_st.st_size < (16LL * 1024LL * 1024LL)) {
        req_bytes += 64ULL * 1024ULL * 1024ULL;
    }

    SceIoDevInfo dev_info;
    memset(&dev_info, 0, sizeof(dev_info));
    if (sceIoDevctl(mount, 0x3001, NULL, 0, &dev_info, sizeof(dev_info)) >= 0 &&
        dev_info.max_size > 0 && (uint64_t)dev_info.free_size < req_bytes) {
        char msg[160];
        unsigned int req_mb = (unsigned int)(req_bytes / (1024ULL * 1024ULL));
        unsigned int free_mb = (unsigned int)((uint64_t)dev_info.free_size / (1024ULL * 1024ULL));
        snprintf(msg, sizeof(msg), "Need %u.%u GB free, only %u.%u GB available on %s.",
                 req_mb / 1024U, ((req_mb % 1024U) * 10U) / 1024U,
                 free_mb / 1024U, ((free_mb % 1024U) * 10U) / 1024U, mount);
        gui_draw_progress_modal("INSUFFICIENT FREE SPACE", msg, 0.0f, "Free up space on SD2Vita before downloading Android OS.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        return -1;
    }

    sceIoMkdir(dir_path, 0777);

    gui_draw_progress_modal("DOWNLOADING ANDROID OS", "Initializing network...", 0.05f, "Connecting to Wi-Fi network stack...", NULL);
    if (net_subsystem_init() < 0) {
        gui_draw_progress_modal("NETWORK ERROR", NULL, 0.0f, "Failed to initialize VitaOS network stack.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        return -1;
    }

    if (!is_network_online()) {
        gui_draw_progress_modal("WI-FI DISCONNECTED", NULL, 0.0f, "Connect to Wi-Fi in VitaOS Settings or copy images via PC.", "TAP SCREEN OR PRESS CROSS TO RETURN");
        sceKernelDelayThread(400 * 1000);
        gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
        net_subsystem_term();
        return -1;
    }

    for (int i = 0; i < 2; i++) {
        char dst_path[160];
        SceIoStat st;
        snprintf(dst_path, sizeof(dst_path), "%sandroid/%s", mount, kImages[i]);
        memset(&st, 0, sizeof(st));
        if (sceIoGetstat(dst_path, &st) >= 0 && st.st_size > 1024 * 1024) {
            continue;
        }
        char url[256];
        char label[128];
        snprintf(url, sizeof(url), "%s/%s", GITHUB_RELEASE_ASSET_BASE, kImages[i]);
        snprintf(label, sizeof(label), "%s -> %sandroid/", kImages[i], mount);
        if (download_single_image(url, dst_path, label) < 0) {
            net_subsystem_term();
            return -1;
        }
    }

    net_subsystem_term();
    gui_draw_progress_modal("ANDROID OS READY", "system.img + vendor.img", 1.0f, "Android OS images downloaded and verified.", "TAP SCREEN OR PRESS CROSS TO CONTINUE");
    sceKernelDelayThread(500 * 1000);
    gui_wait_button_press(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START);
    return 0;
}

