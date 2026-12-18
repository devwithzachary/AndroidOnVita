/*
 * vita_egl_android.cpp - Android EGL 1.4/1.5 Driver for PlayStation Vita SGX543MP4+
 *
 * Bridges Android ANativeWindow / gralloc.default (private_handle_t) and
 * SurfaceFlinger GLESRenderEngine to the clean-room libGLESv2_vita.so driver
 * over /dev/dri/renderD128 (with /dev/dri/card0 fallback).
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <mutex>
#include <vector>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cutils/native_handle.h>
#include <hardware/gralloc.h>
#include <log/log.h>
#include <sync/sync.h>
#include <system/graphics.h>
#include <system/window.h>

#include "gralloc_priv.h"
#include "vita_gl_internal.h"

#ifndef EGL_NO_CONFIG_KHR
#define EGL_NO_CONFIG_KHR ((EGLConfig)0)
#endif
#ifndef EGL_OPENGL_ES3_BIT
#define EGL_OPENGL_ES3_BIT 0x00000040
#endif
#ifndef EGL_RECORDABLE_ANDROID
#define EGL_RECORDABLE_ANDROID 0x3142
#endif
#ifndef EGL_FRAMEBUFFER_TARGET_ANDROID
#define EGL_FRAMEBUFFER_TARGET_ANDROID 0x3147
#endif
#ifndef EGL_SYNC_NATIVE_FENCE_ANDROID
#define EGL_SYNC_NATIVE_FENCE_ANDROID 0x3144
#endif
#ifndef EGL_NO_NATIVE_FENCE_FD_ANDROID
#define EGL_NO_NATIVE_FENCE_FD_ANDROID (-1)
#endif
#ifndef EGL_SYNC_NATIVE_FENCE_FD_ANDROID
#define EGL_SYNC_NATIVE_FENCE_FD_ANDROID 0x3145
#endif
#ifndef EGL_SYNC_NATIVE_FENCE_SIGNALED_ANDROID
#define EGL_SYNC_NATIVE_FENCE_SIGNALED_ANDROID 0x3146
#endif

namespace {

constexpr uint32_t kDefaultWidth = 960U;
constexpr uint32_t kDefaultHeight = 544U;

struct VitaEglConfig {
    EGLint config_id;
    EGLint red_size;
    EGLint green_size;
    EGLint blue_size;
    EGLint alpha_size;
    EGLint buffer_size;
    EGLint depth_size;
    EGLint stencil_size;
    EGLint native_visual_id;
};

static const VitaEglConfig kConfigs[] = {
    {1, 8, 8, 8, 8, 32, 24, 8, HAL_PIXEL_FORMAT_RGBA_8888},
    {2, 8, 8, 8, 8, 32, 24, 8, HAL_PIXEL_FORMAT_BGRA_8888},
    {3, 8, 8, 8, 0, 32, 24, 8, HAL_PIXEL_FORMAT_RGBX_8888},
    {4, 5, 6, 5, 0, 16, 24, 8, HAL_PIXEL_FORMAT_RGB_565},
    {5, 8, 8, 8, 8, 32, 0,  0, HAL_PIXEL_FORMAT_RGBA_8888},
};
constexpr int kNumConfigs = static_cast<int>(sizeof(kConfigs) / sizeof(kConfigs[0]));

enum class SurfaceKind {
    WINDOW,
    PBUFFER,
};

struct VitaEglDisplay {
    int drm_fd = -1;
    bool initialized = false;
    std::mutex lock;
};

struct VitaEglSurface {
    VitaEglDisplay* dpy = nullptr;
    SurfaceKind kind = SurfaceKind::PBUFFER;
    ANativeWindow* win = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t bo_width = 0;
    uint32_t bo_height = 0;
    uint32_t bo_stride = 0;
    uint32_t bo_handle = 0;
    uint64_t bo_size = 0;
    void* bo_map = nullptr;
    uint32_t hw_fmt = VITA_PTLA_FMT_ARGB8888;
    bool is_dram = false;
    EGLint swap_behavior = EGL_BUFFER_DESTROYED;
};

struct VitaEglContext {
    VitaEglDisplay* dpy = nullptr;
    struct vita_gl_context* gl_ctx = nullptr;
    EGLConfig config = nullptr;
    VitaEglSurface* dummy_surface = nullptr;
};

struct VitaEglSync {
    EGLenum type = EGL_SYNC_FENCE_KHR;
    EGLint status = EGL_SIGNALED_KHR;
    int native_fd = -1;
};

static VitaEglDisplay g_display;
static thread_local EGLint g_egl_error = EGL_SUCCESS;
static thread_local VitaEglContext* g_cur_ctx = nullptr;
static thread_local VitaEglSurface* g_cur_draw = nullptr;
static thread_local VitaEglSurface* g_cur_read = nullptr;
static thread_local EGLenum g_cur_api = EGL_OPENGL_ES_API;

static int xioctl(int fd, unsigned long req, void* arg) {
    int r;
    do {
        r = ioctl(fd, req, arg);
    } while (r == -1 && errno == EINTR);
    return r;
}

static uint32_t alignUp(uint32_t v, uint32_t a) {
    return (v + a - 1U) & ~(a - 1U);
}

static EGLBoolean setError(EGLint err, EGLBoolean ret) {
    g_egl_error = err;
    return ret;
}

static void destroySurfaceBo(VitaEglSurface* s) {
    if (!s || !s->dpy) return;
    if (s->bo_map && s->bo_map != MAP_FAILED) {
        munmap(s->bo_map, static_cast<size_t>(s->bo_size));
        s->bo_map = nullptr;
    }
    if (s->bo_handle != 0 && s->dpy->drm_fd >= 0) {
        struct drm_gem_close cl{};
        cl.handle = s->bo_handle;
        xioctl(s->dpy->drm_fd, DRM_IOCTL_GEM_CLOSE, &cl);
        s->bo_handle = 0;
    }
    s->bo_size = 0;
    s->bo_width = 0;
    s->bo_height = 0;
    s->bo_stride = 0;
}

static bool allocSurfaceBo(VitaEglSurface* s, uint32_t w, uint32_t h) {
    destroySurfaceBo(s);
    const uint32_t bw = std::max(32U, w);
    const uint32_t bh = std::max(32U, h);
    const uint32_t stride = alignUp(bw * 4U, 64U);
    const uint64_t bytes = static_cast<uint64_t>(stride) * static_cast<uint64_t>(bh);

    struct drm_vita_gem_create gem{};
    gem.size = bytes;
    gem.align = 4096U;
    gem.flags = 0U;
    bool dram = false;
    if (xioctl(s->dpy->drm_fd, DRM_IOCTL_VITA_GEM_CREATE, &gem) < 0) {
        gem.size = bytes;
        gem.align = 4096U;
        gem.flags = VITA_GEM_CREATE_DRAM;
        if (xioctl(s->dpy->drm_fd, DRM_IOCTL_VITA_GEM_CREATE, &gem) < 0) {
            ALOGE("VITA_GEM_CREATE(%ux%u) failed: %s", bw, bh, strerror(errno));
            return false;
        }
        dram = true;
    }

    void* map = mmap(nullptr, static_cast<size_t>(gem.size), PROT_READ | PROT_WRITE,
                     MAP_SHARED, s->dpy->drm_fd, static_cast<off_t>(gem.mmap_offset));
    if (map == MAP_FAILED) {
        struct drm_gem_close cl{};
        cl.handle = gem.handle;
        xioctl(s->dpy->drm_fd, DRM_IOCTL_GEM_CLOSE, &cl);
        ALOGE("mmap surface BO failed: %s", strerror(errno));
        return false;
    }

    memset(map, 0, static_cast<size_t>(gem.size));
    s->bo_width = bw;
    s->bo_height = bh;
    s->bo_stride = stride;
    s->bo_handle = gem.handle;
    s->bo_size = gem.size;
    s->bo_map = map;
    s->hw_fmt = VITA_PTLA_FMT_ARGB8888;
    s->is_dram = dram;
    return true;
}

static const VitaEglConfig* findConfig(EGLConfig cfg) {
    uintptr_t idx = reinterpret_cast<uintptr_t>(cfg);
    if (idx < 1U || idx > static_cast<uintptr_t>(kNumConfigs)) {
        return nullptr;
    }
    return &kConfigs[idx - 1U];
}

static bool configMatches(const VitaEglConfig& c, const EGLint* attrib_list) {
    if (!attrib_list) return true;
    for (int i = 0; attrib_list[i] != EGL_NONE; i += 2) {
        EGLint attr = attrib_list[i];
        EGLint val = attrib_list[i + 1];
        if (val == EGL_DONT_CARE) continue;
        switch (attr) {
            case EGL_RED_SIZE:
                if (c.red_size < val) return false;
                break;
            case EGL_GREEN_SIZE:
                if (c.green_size < val) return false;
                break;
            case EGL_BLUE_SIZE:
                if (c.blue_size < val) return false;
                break;
            case EGL_ALPHA_SIZE:
                if (c.alpha_size < val) return false;
                break;
            case EGL_BUFFER_SIZE:
                if (c.buffer_size < val) return false;
                break;
            case EGL_DEPTH_SIZE:
                if (c.depth_size < val) return false;
                break;
            case EGL_STENCIL_SIZE:
                if (c.stencil_size < val) return false;
                break;
            case EGL_RENDERABLE_TYPE:
                if ((val & ~(EGL_OPENGL_ES_BIT | EGL_OPENGL_ES2_BIT)) != 0) return false;
                break;
            case EGL_SURFACE_TYPE:
                if ((val & ~(EGL_WINDOW_BIT | EGL_PBUFFER_BIT | EGL_PIXMAP_BIT)) != 0) return false;
                break;
            case EGL_NATIVE_VISUAL_ID:
                if (c.native_visual_id != val) return false;
                break;
            case EGL_CONFIG_ID:
                if (c.config_id != val) return false;
                break;
            case EGL_RECORDABLE_ANDROID:
            case EGL_FRAMEBUFFER_TARGET_ANDROID:
                break;
            default:
                break;
        }
    }
    return true;
}

}  // namespace

extern "C" {

VITA_GL_EXPORT EGLint eglGetError(void) {
    EGLint err = g_egl_error;
    g_egl_error = EGL_SUCCESS;
    return err;
}

VITA_GL_EXPORT EGLDisplay eglGetDisplay(EGLNativeDisplayType display_id) {
    (void)display_id;
    g_egl_error = EGL_SUCCESS;
    return reinterpret_cast<EGLDisplay>(&g_display);
}

VITA_GL_EXPORT EGLBoolean eglInitialize(EGLDisplay dpy, EGLint* major, EGLint* minor) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display)) {
        return setError(EGL_BAD_DISPLAY, EGL_FALSE);
    }
    std::lock_guard<std::mutex> lk(g_display.lock);
    if (!g_display.initialized) {
        int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        }
        if (fd < 0) {
            ALOGE("Failed to open /dev/dri/renderD128 or card0: %s", strerror(errno));
            return setError(EGL_NOT_INITIALIZED, EGL_FALSE);
        }
        struct drm_vita_set_gpu_clk clk{};
        clk.target_mhz = 222U;
        clk.flags = VITA_GPU_CLK_AUTO_RESTORE;
        xioctl(fd, DRM_IOCTL_VITA_SET_GPU_CLK, &clk);
        g_display.drm_fd = fd;
        g_display.initialized = true;
        ALOGI("Initialized libEGL_vita (fd=%d, GPU=%u MHz)", fd, clk.actual_mhz);
    }
    if (major) *major = 1;
    if (minor) *minor = 4;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglTerminate(EGLDisplay dpy) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display)) {
        return setError(EGL_BAD_DISPLAY, EGL_FALSE);
    }
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT const char* eglQueryString(EGLDisplay dpy, EGLint name) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        setError(EGL_NOT_INITIALIZED, EGL_FALSE);
        return nullptr;
    }
    g_egl_error = EGL_SUCCESS;
    switch (name) {
        case EGL_VENDOR:
            return "AndroidOnVita (PowerVR SGX543MP4+)";
        case EGL_VERSION:
            return "1.4 Android Vita SGX543";
        case EGL_EXTENSIONS:
            return "EGL_KHR_image_base EGL_KHR_image EGL_ANDROID_image_native_buffer "
                   "EGL_KHR_fence_sync "
                   "EGL_KHR_surfaceless_context EGL_KHR_no_config_context "
                   "EGL_KHR_create_context EGL_KHR_swap_buffers_with_damage "
                   "EGL_ANDROID_presentation_time EGL_ANDROID_recordable "
                   "EGL_ANDROID_framebuffer_target";
        case EGL_CLIENT_APIS:
            return "OpenGL_ES";
        default:
            setError(EGL_BAD_PARAMETER, EGL_FALSE);
            return nullptr;
    }
}

VITA_GL_EXPORT EGLBoolean eglGetConfigs(EGLDisplay dpy, EGLConfig* configs,
                                         EGLint config_size, EGLint* num_config) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        return setError(EGL_NOT_INITIALIZED, EGL_FALSE);
    }
    if (!num_config) return setError(EGL_BAD_PARAMETER, EGL_FALSE);
    if (!configs) {
        *num_config = kNumConfigs;
        return setError(EGL_SUCCESS, EGL_TRUE);
    }
    EGLint n = std::min(config_size, kNumConfigs);
    for (EGLint i = 0; i < n; ++i) {
        configs[i] = reinterpret_cast<EGLConfig>(static_cast<uintptr_t>(i + 1));
    }
    *num_config = n;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglChooseConfig(EGLDisplay dpy, const EGLint* attrib_list,
                                           EGLConfig* configs, EGLint config_size,
                                           EGLint* num_config) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        return setError(EGL_NOT_INITIALIZED, EGL_FALSE);
    }
    if (!num_config) return setError(EGL_BAD_PARAMETER, EGL_FALSE);

    EGLint matched = 0;
    for (int i = 0; i < kNumConfigs; ++i) {
        if (configMatches(kConfigs[i], attrib_list)) {
            if (configs && matched < config_size) {
                configs[matched] = reinterpret_cast<EGLConfig>(static_cast<uintptr_t>(i + 1));
            }
            ++matched;
        }
    }
    *num_config = configs ? std::min(matched, config_size) : matched;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglGetConfigAttrib(EGLDisplay dpy, EGLConfig config,
                                              EGLint attribute, EGLint* value) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        return setError(EGL_NOT_INITIALIZED, EGL_FALSE);
    }
    const VitaEglConfig* c = findConfig(config);
    if (!c || !value) return setError(EGL_BAD_CONFIG, EGL_FALSE);

    switch (attribute) {
        case EGL_CONFIG_ID: *value = c->config_id; break;
        case EGL_RED_SIZE: *value = c->red_size; break;
        case EGL_GREEN_SIZE: *value = c->green_size; break;
        case EGL_BLUE_SIZE: *value = c->blue_size; break;
        case EGL_ALPHA_SIZE: *value = c->alpha_size; break;
        case EGL_BUFFER_SIZE: *value = c->buffer_size; break;
        case EGL_DEPTH_SIZE: *value = c->depth_size; break;
        case EGL_STENCIL_SIZE: *value = c->stencil_size; break;
        case EGL_NATIVE_VISUAL_ID: *value = c->native_visual_id; break;
        case EGL_NATIVE_VISUAL_TYPE: *value = 0; break;
        case EGL_NATIVE_RENDERABLE: *value = EGL_TRUE; break;
        case EGL_SURFACE_TYPE:
            *value = EGL_WINDOW_BIT | EGL_PBUFFER_BIT | EGL_PIXMAP_BIT;
            break;
        case EGL_RENDERABLE_TYPE: *value = EGL_OPENGL_ES2_BIT | EGL_OPENGL_ES_BIT; break;
        case EGL_CONFIG_CAVEAT: *value = EGL_NONE; break;
        case EGL_MAX_PBUFFER_WIDTH: *value = 2048; break;
        case EGL_MAX_PBUFFER_HEIGHT: *value = 2048; break;
        case EGL_MAX_PBUFFER_PIXELS: *value = 2048 * 2048; break;
        case EGL_SAMPLES: *value = 0; break;
        case EGL_SAMPLE_BUFFERS: *value = 0; break;
        case EGL_LEVEL: *value = 0; break;
        case EGL_TRANSPARENT_TYPE: *value = EGL_NONE; break;
        case EGL_RECORDABLE_ANDROID: *value = EGL_TRUE; break;
        case EGL_FRAMEBUFFER_TARGET_ANDROID: *value = EGL_TRUE; break;
        default: *value = 0; break;
    }
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLSurface eglCreateWindowSurface(EGLDisplay dpy, EGLConfig config,
                                                 EGLNativeWindowType win,
                                                 const EGLint* attrib_list) {
    (void)config;
    (void)attrib_list;
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        setError(EGL_NOT_INITIALIZED, EGL_FALSE);
        return EGL_NO_SURFACE;
    }
    ANativeWindow* anw = reinterpret_cast<ANativeWindow*>(win);
    if (!anw) {
        setError(EGL_BAD_NATIVE_WINDOW, EGL_FALSE);
        return EGL_NO_SURFACE;
    }

    int w = 0;
    int h = 0;
    if (anw->query(anw, NATIVE_WINDOW_WIDTH, &w) != 0 || w <= 0) w = kDefaultWidth;
    if (anw->query(anw, NATIVE_WINDOW_HEIGHT, &h) != 0 || h <= 0) h = kDefaultHeight;

    native_window_set_buffers_format(anw, HAL_PIXEL_FORMAT_BGRA_8888);
    native_window_set_usage(anw, GRALLOC_USAGE_SW_WRITE_OFTEN | GRALLOC_USAGE_HW_RENDER |
                                     GRALLOC_USAGE_HW_TEXTURE);

    auto* s = new VitaEglSurface();
    s->dpy = &g_display;
    s->kind = SurfaceKind::WINDOW;
    s->win = anw;
    s->width = static_cast<uint32_t>(w);
    s->height = static_cast<uint32_t>(h);
    if (!allocSurfaceBo(s, s->width, s->height)) {
        delete s;
        setError(EGL_BAD_ALLOC, EGL_FALSE);
        return EGL_NO_SURFACE;
    }

    g_egl_error = EGL_SUCCESS;
    return reinterpret_cast<EGLSurface>(s);
}

VITA_GL_EXPORT EGLSurface eglCreatePbufferSurface(EGLDisplay dpy, EGLConfig config,
                                                  const EGLint* attrib_list) {
    (void)config;
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        setError(EGL_NOT_INITIALIZED, EGL_FALSE);
        return EGL_NO_SURFACE;
    }
    uint32_t w = 32U;
    uint32_t h = 32U;
    if (attrib_list) {
        for (int i = 0; attrib_list[i] != EGL_NONE; i += 2) {
            if (attrib_list[i] == EGL_WIDTH && attrib_list[i + 1] > 0) {
                w = static_cast<uint32_t>(attrib_list[i + 1]);
            } else if (attrib_list[i] == EGL_HEIGHT && attrib_list[i + 1] > 0) {
                h = static_cast<uint32_t>(attrib_list[i + 1]);
            }
        }
    }

    auto* s = new VitaEglSurface();
    s->dpy = &g_display;
    s->kind = SurfaceKind::PBUFFER;
    s->width = w;
    s->height = h;
    if (!allocSurfaceBo(s, w, h)) {
        delete s;
        setError(EGL_BAD_ALLOC, EGL_FALSE);
        return EGL_NO_SURFACE;
    }

    g_egl_error = EGL_SUCCESS;
    return reinterpret_cast<EGLSurface>(s);
}

VITA_GL_EXPORT EGLBoolean eglDestroySurface(EGLDisplay dpy, EGLSurface surface) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display)) {
        return setError(EGL_BAD_DISPLAY, EGL_FALSE);
    }
    auto* s = reinterpret_cast<VitaEglSurface*>(surface);
    if (!s) return setError(EGL_BAD_SURFACE, EGL_FALSE);
    destroySurfaceBo(s);
    delete s;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglQuerySurface(EGLDisplay dpy, EGLSurface surface,
                                           EGLint attribute, EGLint* value) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display)) {
        return setError(EGL_BAD_DISPLAY, EGL_FALSE);
    }
    auto* s = reinterpret_cast<VitaEglSurface*>(surface);
    if (!s || !value) return setError(EGL_BAD_SURFACE, EGL_FALSE);

    switch (attribute) {
        case EGL_WIDTH: *value = static_cast<EGLint>(s->width); break;
        case EGL_HEIGHT: *value = static_cast<EGLint>(s->height); break;
        case EGL_CONFIG_ID: *value = 1; break;
        case EGL_LARGEST_PBUFFER: *value = EGL_FALSE; break;
        case EGL_RENDER_BUFFER: *value = EGL_BACK_BUFFER; break;
        case EGL_SWAP_BEHAVIOR: *value = s->swap_behavior; break;
#ifdef EGL_BUFFER_AGE_EXT
        case EGL_BUFFER_AGE_EXT: *value = 0; break;
#endif
        default: *value = 0; break;
    }
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglSurfaceAttrib(EGLDisplay dpy, EGLSurface surface,
                                           EGLint attribute, EGLint value) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        return setError(EGL_NOT_INITIALIZED, EGL_FALSE);
    }
    auto* s = reinterpret_cast<VitaEglSurface*>(surface);
    if (!s) return setError(EGL_BAD_SURFACE, EGL_FALSE);

    if (attribute == EGL_SWAP_BEHAVIOR) {
        if (value != EGL_BUFFER_PRESERVED && value != EGL_BUFFER_DESTROYED) {
            return setError(EGL_BAD_PARAMETER, EGL_FALSE);
        }
        s->swap_behavior = value;
    }
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLContext eglCreateContext(EGLDisplay dpy, EGLConfig config,
                                           EGLContext share_context,
                                           const EGLint* attrib_list) {
    (void)share_context;
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        setError(EGL_NOT_INITIALIZED, EGL_FALSE);
        return EGL_NO_CONTEXT;
    }
    if (config != EGL_NO_CONFIG_KHR && !findConfig(config)) {
        setError(EGL_BAD_CONFIG, EGL_FALSE);
        return EGL_NO_CONTEXT;
    }

    if (attrib_list) {
        for (int i = 0; attrib_list[i] != EGL_NONE; i += 2) {
            if (attrib_list[i] == EGL_CONTEXT_CLIENT_VERSION && attrib_list[i + 1] > 2) {
                setError(EGL_BAD_CONFIG, EGL_FALSE);
                return EGL_NO_CONTEXT;
            }
        }
    }

    struct vita_gl_context* gl_ctx = vita_gl_ctx_create(g_display.drm_fd);
    if (!gl_ctx) {
        setError(EGL_BAD_ALLOC, EGL_FALSE);
        return EGL_NO_CONTEXT;
    }

    auto* ctx = new VitaEglContext();
    ctx->dpy = &g_display;
    ctx->gl_ctx = gl_ctx;
    ctx->config = config;
    g_egl_error = EGL_SUCCESS;
    return reinterpret_cast<EGLContext>(ctx);
}

VITA_GL_EXPORT EGLBoolean eglDestroyContext(EGLDisplay dpy, EGLContext ctx_in) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display)) {
        return setError(EGL_BAD_DISPLAY, EGL_FALSE);
    }
    auto* ctx = reinterpret_cast<VitaEglContext*>(ctx_in);
    if (!ctx) return setError(EGL_BAD_CONTEXT, EGL_FALSE);
    if (g_cur_ctx == ctx) {
        vita_gl_ctx_make_current(nullptr, -1, 0, 0, 0, 0, 0, nullptr);
        g_cur_ctx = nullptr;
        g_cur_draw = nullptr;
        g_cur_read = nullptr;
    }
    if (ctx->dummy_surface) {
        destroySurfaceBo(ctx->dummy_surface);
        delete ctx->dummy_surface;
        ctx->dummy_surface = nullptr;
    }
    if (ctx->gl_ctx) {
        vita_gl_ctx_destroy(ctx->gl_ctx);
        ctx->gl_ctx = nullptr;
    }
    delete ctx;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglQueryContext(EGLDisplay dpy, EGLContext ctx_in,
                                           EGLint attribute, EGLint* value) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        return setError(EGL_NOT_INITIALIZED, EGL_FALSE);
    }
    auto* ctx = reinterpret_cast<VitaEglContext*>(ctx_in);
    if (!ctx) return setError(EGL_BAD_CONTEXT, EGL_FALSE);
    if (!value) return setError(EGL_BAD_PARAMETER, EGL_FALSE);

    switch (attribute) {
        case EGL_CONFIG_ID: *value = 1; break;
        case EGL_CONTEXT_CLIENT_TYPE: *value = EGL_OPENGL_ES_API; break;
        case EGL_CONTEXT_CLIENT_VERSION: *value = 2; break;
        case EGL_RENDER_BUFFER: *value = EGL_BACK_BUFFER; break;
        default: return setError(EGL_BAD_ATTRIBUTE, EGL_FALSE);
    }
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglReleaseThread(void) {
    g_cur_ctx = nullptr;
    g_cur_draw = nullptr;
    g_cur_read = nullptr;
    g_egl_error = EGL_SUCCESS;
    return EGL_TRUE;
}

VITA_GL_EXPORT EGLBoolean eglMakeCurrent(EGLDisplay dpy, EGLSurface draw,
                                          EGLSurface read, EGLContext ctx_in) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        return setError(EGL_NOT_INITIALIZED, EGL_FALSE);
    }
    if (ctx_in == EGL_NO_CONTEXT) {
        vita_gl_ctx_make_current(nullptr, -1, 0, 0, 0, 0, 0, nullptr);
        g_cur_ctx = nullptr;
        g_cur_draw = nullptr;
        g_cur_read = nullptr;
        return setError(EGL_SUCCESS, EGL_TRUE);
    }

    auto* ctx = reinterpret_cast<VitaEglContext*>(ctx_in);
    auto* s = reinterpret_cast<VitaEglSurface*>(draw);
    if (!s) {
        if (!ctx->dummy_surface) {
            auto* dummy = new VitaEglSurface();
            dummy->dpy = &g_display;
            dummy->kind = SurfaceKind::PBUFFER;
            dummy->width = 32;
            dummy->height = 32;
            if (!allocSurfaceBo(dummy, 32, 32)) {
                delete dummy;
                return setError(EGL_BAD_ALLOC, EGL_FALSE);
            }
            ctx->dummy_surface = dummy;
        }
        s = ctx->dummy_surface;
    }

    vita_gl_ctx_make_current(ctx->gl_ctx, g_display.drm_fd, s->bo_handle, s->bo_stride,
                             s->hw_fmt, s->bo_width, s->bo_height, s->bo_map);
    g_cur_ctx = ctx;
    g_cur_draw = reinterpret_cast<VitaEglSurface*>(draw);
    g_cur_read = reinterpret_cast<VitaEglSurface*>(read);
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglSwapBuffers(EGLDisplay dpy, EGLSurface surface) {
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        return setError(EGL_NOT_INITIALIZED, EGL_FALSE);
    }
    auto* s = reinterpret_cast<VitaEglSurface*>(surface);
    if (!s) return setError(EGL_BAD_SURFACE, EGL_FALSE);

    if (g_cur_ctx && g_cur_ctx->gl_ctx) {
        vita_gl_ctx_flush(g_cur_ctx->gl_ctx);
    }

    if (s->kind != SurfaceKind::WINDOW || !s->win) {
        return setError(EGL_SUCCESS, EGL_TRUE);
    }

    ANativeWindowBuffer* anb = nullptr;
    int fenceFd = -1;
    if (s->win->dequeueBuffer(s->win, &anb, &fenceFd) != 0 || !anb) {
        return setError(EGL_BAD_SURFACE, EGL_FALSE);
    }
    if (fenceFd >= 0) {
        sync_wait(fenceFd, 1000);
        close(fenceFd);
    }

    if (private_handle_t::validate(anb->handle) == 0) {
        const auto* hnd = reinterpret_cast<const private_handle_t*>(anb->handle);
        if (hnd->fd >= 0 && hnd->size > 0) {
            void* dstMap = mmap(nullptr, static_cast<size_t>(hnd->size),
                                PROT_READ | PROT_WRITE, MAP_SHARED, hnd->fd, 0);
            if (dstMap != MAP_FAILED) {
                const uint32_t copyW = std::min(s->bo_width, static_cast<uint32_t>(anb->width));
                const uint32_t copyH = std::min(s->bo_height, static_cast<uint32_t>(anb->height));
                const uint32_t srcYOff = (s->bo_height > copyH) ? (s->bo_height - copyH) : 0U;
                const uint32_t dstStrideBytes = static_cast<uint32_t>(anb->stride) * 4U;

                bool copied = false;
                if (!s->is_dram && copyW > 0 && copyH > 0) {
                    struct drm_vita_ptla_readback rdb{};
                    rdb.dst_ptr = reinterpret_cast<uint64_t>(dstMap);
                    rdb.src_handle = s->bo_handle;
                    rdb.src_offset = srcYOff * s->bo_stride;
                    rdb.src_stride = s->bo_stride;
                    rdb.dst_stride = dstStrideBytes;
                    rdb.fmt = VITA_PTLA_FMT_ARGB8888;
                    rdb.width = copyW;
                    rdb.height = copyH;
                    if (xioctl(g_display.drm_fd, DRM_IOCTL_VITA_PTLA_READBACK, &rdb) == 0) {
                        copied = true;
                    }
                }
                if (!copied && s->bo_map) {
                    const uint8_t* srcBytes = static_cast<const uint8_t*>(s->bo_map);
                    uint8_t* dstBytes = static_cast<uint8_t*>(dstMap);
                    const uint32_t rowBytes = copyW * 4U;
                    for (uint32_t y = 0; y < copyH; ++y) {
                        memcpy(dstBytes + y * dstStrideBytes,
                               srcBytes + (y + srcYOff) * s->bo_stride, rowBytes);
                    }
                }
                munmap(dstMap, static_cast<size_t>(hnd->size));
            }
        }
    }

    s->win->queueBuffer(s->win, anb, -1);

    int curW = 0;
    int curH = 0;
    if (s->win->query(s->win, NATIVE_WINDOW_WIDTH, &curW) == 0 &&
        s->win->query(s->win, NATIVE_WINDOW_HEIGHT, &curH) == 0 &&
        curW > 0 && curH > 0 &&
        (static_cast<uint32_t>(curW) != s->width ||
         static_cast<uint32_t>(curH) != s->height)) {
        s->width = static_cast<uint32_t>(curW);
        s->height = static_cast<uint32_t>(curH);
        if (allocSurfaceBo(s, s->width, s->height) && g_cur_ctx && g_cur_draw == s) {
            vita_gl_ctx_update_surface(g_cur_ctx->gl_ctx, s->bo_handle, s->bo_stride,
                                       s->hw_fmt, s->bo_width, s->bo_height, s->bo_map);
        }
    }

    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglSwapBuffersWithDamageKHR(EGLDisplay dpy, EGLSurface surface,
                                                       EGLint* rects, EGLint n_rects) {
    (void)rects;
    (void)n_rects;
    return eglSwapBuffers(dpy, surface);
}

VITA_GL_EXPORT EGLBoolean eglSetDamageRegionKHR(EGLDisplay dpy, EGLSurface surface,
                                                EGLint* rects, EGLint n_rects) {
    (void)rects;
    (void)n_rects;
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        return setError(EGL_NOT_INITIALIZED, EGL_FALSE);
    }
    if (!surface) return setError(EGL_BAD_SURFACE, EGL_FALSE);
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglSwapInterval(EGLDisplay dpy, EGLint interval) {
    (void)dpy;
    (void)interval;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglBindAPI(EGLenum api) {
    if (api != EGL_OPENGL_ES_API) return setError(EGL_BAD_PARAMETER, EGL_FALSE);
    g_cur_api = api;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLenum eglQueryAPI(void) {
    return g_cur_api;
}

VITA_GL_EXPORT EGLContext eglGetCurrentContext(void) {
    return reinterpret_cast<EGLContext>(g_cur_ctx);
}

VITA_GL_EXPORT EGLSurface eglGetCurrentSurface(EGLint readdraw) {
    if (readdraw == EGL_DRAW) return reinterpret_cast<EGLSurface>(g_cur_draw);
    if (readdraw == EGL_READ) return reinterpret_cast<EGLSurface>(g_cur_read);
    setError(EGL_BAD_PARAMETER, EGL_FALSE);
    return EGL_NO_SURFACE;
}

VITA_GL_EXPORT EGLDisplay eglGetCurrentDisplay(void) {
    return g_cur_ctx ? reinterpret_cast<EGLDisplay>(&g_display) : EGL_NO_DISPLAY;
}

VITA_GL_EXPORT EGLBoolean eglWaitClient(void) {
    if (g_cur_ctx && g_cur_ctx->gl_ctx) vita_gl_ctx_flush(g_cur_ctx->gl_ctx);
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglWaitGL(void) {
    return eglWaitClient();
}

VITA_GL_EXPORT EGLBoolean eglWaitNative(EGLint engine) {
    (void)engine;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLImageKHR eglCreateImageKHR(EGLDisplay dpy, EGLContext ctx, EGLenum target,
                                             EGLClientBuffer buffer, const EGLint* attrib_list) {
    (void)ctx;
    (void)attrib_list;
    if (dpy != reinterpret_cast<EGLDisplay>(&g_display) || !g_display.initialized) {
        setError(EGL_NOT_INITIALIZED, EGL_FALSE);
        return EGL_NO_IMAGE_KHR;
    }
    if (target != EGL_NATIVE_BUFFER_ANDROID || !buffer) {
        setError(EGL_BAD_PARAMETER, EGL_FALSE);
        return EGL_NO_IMAGE_KHR;
    }

    auto* anb = reinterpret_cast<ANativeWindowBuffer*>(buffer);
    if (!anb->handle || private_handle_t::validate(anb->handle) < 0) {
        setError(EGL_BAD_PARAMETER, EGL_FALSE);
        return EGL_NO_IMAGE_KHR;
    }

    const auto* hnd = reinterpret_cast<const private_handle_t*>(anb->handle);
    if (hnd->fd < 0 || anb->width <= 0 || anb->height <= 0) {
        setError(EGL_BAD_PARAMETER, EGL_FALSE);
        return EGL_NO_IMAGE_KHR;
    }

    const uint32_t bpp = (anb->format == HAL_PIXEL_FORMAT_RGB_565) ? 2U : 4U;
    const uint32_t w = static_cast<uint32_t>(anb->width);
    const uint32_t h = static_cast<uint32_t>(anb->height);
    const uint32_t texStride = alignUp(w * bpp, 16U);
    const uint64_t bytes = static_cast<uint64_t>(texStride) * static_cast<uint64_t>(h);

    struct drm_vita_gem_create gem{};
    gem.size = bytes;
    gem.align = 4096U;
    gem.flags = VITA_GEM_CREATE_DRAM;
    if (xioctl(g_display.drm_fd, DRM_IOCTL_VITA_GEM_CREATE, &gem) < 0) {
        gem.size = bytes;
        gem.align = 4096U;
        gem.flags = 0U;
        if (xioctl(g_display.drm_fd, DRM_IOCTL_VITA_GEM_CREATE, &gem) < 0) {
            setError(EGL_BAD_ALLOC, EGL_FALSE);
            return EGL_NO_IMAGE_KHR;
        }
    }

    void* srcMap = mmap(nullptr, static_cast<size_t>(hnd->size), PROT_READ, MAP_SHARED, hnd->fd, 0);
    void* dstMap = mmap(nullptr, static_cast<size_t>(gem.size), PROT_READ | PROT_WRITE, MAP_SHARED,
                        g_display.drm_fd, static_cast<off_t>(gem.mmap_offset));
    if (srcMap != MAP_FAILED && dstMap != MAP_FAILED) {
        const uint8_t* srcBytes = static_cast<const uint8_t*>(srcMap);
        uint8_t* dstBytes = static_cast<uint8_t*>(dstMap);
        const uint32_t srcStride = static_cast<uint32_t>(anb->stride) * bpp;
        const uint32_t rowBytes = w * bpp;
        for (uint32_t y = 0; y < h; ++y) {
            memcpy(dstBytes + y * texStride, srcBytes + y * srcStride, rowBytes);
        }
    }
    if (srcMap != MAP_FAILED) munmap(srcMap, static_cast<size_t>(hnd->size));
    if (dstMap != MAP_FAILED) munmap(dstMap, static_cast<size_t>(gem.size));

    auto* img = new vita_egl_image();
    img->magic = VITA_EGL_IMAGE_MAGIC;
    img->drm_fd = g_display.drm_fd;
    img->gem_handle = gem.handle;
    img->sgx_va = gem.sgx_va;
    img->width = w;
    img->height = h;
    img->stride = texStride;
    img->offset = 0;
    img->owns_handle = 1;
    if (anb->format == HAL_PIXEL_FORMAT_RGB_565) {
        img->hw_fmt = VITA_PTLA_FMT_RGB565;
    } else if (anb->format == HAL_PIXEL_FORMAT_BGRA_8888) {
        img->hw_fmt = VITA_PTLA_FMT_ARGB8888;
    } else {
        img->hw_fmt = VITA_TEX_FMT_ABGR8888;
    }

    g_egl_error = EGL_SUCCESS;
    return reinterpret_cast<EGLImageKHR>(img);
}

VITA_GL_EXPORT EGLBoolean eglDestroyImageKHR(EGLDisplay dpy, EGLImageKHR image) {
    (void)dpy;
    auto* img = reinterpret_cast<vita_egl_image*>(image);
    if (!img || img->magic != VITA_EGL_IMAGE_MAGIC) {
        return setError(EGL_BAD_PARAMETER, EGL_FALSE);
    }
    if (img->owns_handle && img->gem_handle != 0 && img->drm_fd >= 0) {
        struct drm_gem_close cl{};
        cl.handle = img->gem_handle;
        xioctl(img->drm_fd, DRM_IOCTL_GEM_CLOSE, &cl);
    }
    img->magic = 0;
    delete img;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLSyncKHR eglCreateSyncKHR(EGLDisplay dpy, EGLenum type, const EGLint* attrib_list) {
    (void)dpy;
    (void)attrib_list;
    if (g_cur_ctx && g_cur_ctx->gl_ctx) {
        vita_gl_ctx_flush(g_cur_ctx->gl_ctx);
    }
    auto* sync = new VitaEglSync();
    sync->type = type;
    sync->status = EGL_SIGNALED_KHR;
    sync->native_fd = -1;
    g_egl_error = EGL_SUCCESS;
    return reinterpret_cast<EGLSyncKHR>(sync);
}

VITA_GL_EXPORT EGLBoolean eglDestroySyncKHR(EGLDisplay dpy, EGLSyncKHR sync_in) {
    (void)dpy;
    auto* sync = reinterpret_cast<VitaEglSync*>(sync_in);
    if (!sync) return setError(EGL_BAD_PARAMETER, EGL_FALSE);
    if (sync->native_fd >= 0) close(sync->native_fd);
    delete sync;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLint eglClientWaitSyncKHR(EGLDisplay dpy, EGLSyncKHR sync_in,
                                           EGLint flags, EGLTimeKHR timeout) {
    (void)dpy;
    (void)flags;
    (void)timeout;
    if (!sync_in) {
        setError(EGL_BAD_PARAMETER, EGL_FALSE);
        return EGL_FALSE;
    }
    g_egl_error = EGL_SUCCESS;
    return EGL_CONDITION_SATISFIED_KHR;
}

VITA_GL_EXPORT EGLBoolean eglWaitSyncKHR(EGLDisplay dpy, EGLSyncKHR sync_in, EGLint flags) {
    (void)dpy;
    (void)sync_in;
    (void)flags;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLBoolean eglGetSyncAttribKHR(EGLDisplay dpy, EGLSyncKHR sync_in,
                                              EGLint attribute, EGLint* value) {
    (void)dpy;
    auto* sync = reinterpret_cast<VitaEglSync*>(sync_in);
    if (!sync || !value) return setError(EGL_BAD_PARAMETER, EGL_FALSE);
    if (attribute == EGL_SYNC_TYPE_KHR) {
        *value = static_cast<EGLint>(sync->type);
    } else if (attribute == EGL_SYNC_STATUS_KHR) {
        *value = sync->status;
    } else if (attribute == EGL_SYNC_CONDITION_KHR) {
        *value = EGL_SYNC_PRIOR_COMMANDS_COMPLETE_KHR;
    } else {
        return setError(EGL_BAD_ATTRIBUTE, EGL_FALSE);
    }
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT EGLint eglDupNativeFenceFDANDROID(EGLDisplay dpy, EGLSyncKHR sync_in) {
    (void)dpy;
    (void)sync_in;
    g_egl_error = EGL_SUCCESS;
    return EGL_NO_NATIVE_FENCE_FD_ANDROID;
}

VITA_GL_EXPORT EGLBoolean eglPresentationTimeANDROID(EGLDisplay dpy, EGLSurface surface,
                                                    EGLnsecsANDROID time) {
    (void)dpy;
    (void)surface;
    (void)time;
    return setError(EGL_SUCCESS, EGL_TRUE);
}

VITA_GL_EXPORT __eglMustCastToProperFunctionPointerType eglGetProcAddress(const char* procname) {
    if (!procname) return nullptr;
    if (strcmp(procname, "eglCreateImageKHR") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglCreateImageKHR);
    if (strcmp(procname, "eglDestroyImageKHR") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglDestroyImageKHR);
    if (strcmp(procname, "eglCreateSyncKHR") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglCreateSyncKHR);
    if (strcmp(procname, "eglDestroySyncKHR") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglDestroySyncKHR);
    if (strcmp(procname, "eglClientWaitSyncKHR") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglClientWaitSyncKHR);
    if (strcmp(procname, "eglWaitSyncKHR") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglWaitSyncKHR);
    if (strcmp(procname, "eglGetSyncAttribKHR") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglGetSyncAttribKHR);
    if (strcmp(procname, "eglDupNativeFenceFDANDROID") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglDupNativeFenceFDANDROID);
    if (strcmp(procname, "eglSwapBuffersWithDamageKHR") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglSwapBuffersWithDamageKHR);
    if (strcmp(procname, "eglSetDamageRegionKHR") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglSetDamageRegionKHR);
    if (strcmp(procname, "eglPresentationTimeANDROID") == 0)
        return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(eglPresentationTimeANDROID);

    return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(
        vita_gl_get_proc_address(procname));
}

}  // extern "C"
