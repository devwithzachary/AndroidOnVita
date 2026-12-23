/*
 * Hardware Composer 2 (HWC2) HAL for PlayStation Vita (vita-drm + PowerVR SGX543MP4+).
 *
 * Uses /dev/dri/card0 for KMS atomic/dumb CDRAM scanout, real 60 Hz hardware VSYNC,
 * and DRM_IOCTL_VITA_SUBMIT_3D for hardware layer composition at 222 MHz.
 */

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include <cutils/native_handle.h>
#include <cutils/properties.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <hardware/gralloc.h>
#include <hardware/hardware.h>
#include <hardware/hwcomposer2.h>
#include <log/log.h>
#include <sync/sync.h>
#include <system/graphics.h>

#include "gralloc_priv.h"
#include "vita_drm.h"
#include "vita_pixel_conv.h"

namespace {

constexpr hwc2_display_t kPrimaryDisplayId = 0;
constexpr hwc2_config_t kDefaultConfigId = 0;
constexpr uint32_t kVertexPoolBytes = 64U * 1024U;
constexpr uint32_t kMaxSceneCmds = 256U;

/*
 * Validated 24-dword SGX543 USSE2 fragment shader for premultiplied alpha:
 *   texture sample * frag_rgba + SOP2 ONE, ONE_MINUS_SRC_ALPHA (0x81848A1DU)
 */
static const uint32_t kUssePremultBlend[24] = {
    0x00000000U, 0xFA440700U, 0x00800000U, 0xFCA00000U, 0x80000082U,
    0x00800084U, 0xC0000002U, 0x00800080U, 0x80140082U, 0x00800104U,
    0xC0140002U, 0x00800100U, 0x804010C2U, 0x00800084U, 0xC0401042U,
    0x00800080U, 0x805410C2U, 0x00800104U, 0xC0541042U, 0x00800100U,
    0x001D8002U, 0x40800C3CU, 0x10000000U, 0x81848A1DU,
};

static inline uint32_t f2u(float f) {
    uint32_t u = 0;
    memcpy(&u, &f, sizeof(u));
    return u;
}

static int xioctl(int fd, unsigned long req, void* arg) {
    int r;
    do {
        r = ioctl(fd, req, arg);
    } while (r == -1 && errno == EINTR);
    return r;
}

static uint32_t alignUp(uint32_t val, uint32_t align) {
    return (val + align - 1U) & ~(align - 1U);
}

static bool isYuv420Format(int format) {
    return format == HAL_PIXEL_FORMAT_YV12 ||
           format == HAL_PIXEL_FORMAT_YCbCr_420_888;
}

static uint32_t bytesPerPixelForFormat(int format) {
    switch (format) {
        case HAL_PIXEL_FORMAT_RGBA_8888:
        case HAL_PIXEL_FORMAT_RGBX_8888:
        case HAL_PIXEL_FORMAT_BGRA_8888:
            return 4U;
        case HAL_PIXEL_FORMAT_RGB_565:
            return 2U;
        default:
            return 0U;
    }
}

struct ScanoutBuffer {
    uint32_t handle = 0;
    uint32_t fb_id = 0;
    uint32_t pitch = 0;
    uint64_t size = 0;
};

struct CachedTextureBo {
    uint32_t handle = 0;
    uint64_t size = 0;
    uint64_t mmap_offset = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t tex_stride = 0;
    uint32_t bpp = 0;
    bool is_dram = false;
    void* map = nullptr;
};

struct PrimeCacheSlot {
    int fd = -1;
    ino_t ino = 0;
    uint32_t handle = 0;
};

struct VitaLayer {
    hwc2_layer_t id = 0;
    int32_t compositionType = HWC2_COMPOSITION_DEVICE;
    int32_t validatedType = HWC2_COMPOSITION_DEVICE;
    int32_t blendMode = HWC2_BLEND_MODE_PREMULTIPLIED;
    int32_t transform = 0;
    uint32_t zOrder = 0;
    float planeAlpha = 1.0f;
    hwc_color_t color{0, 0, 0, 255};
    hwc_rect_t displayFrame{0, 0, 0, 0};
    hwc_frect_t sourceCrop{0.0f, 0.0f, 0.0f, 0.0f};
    buffer_handle_t buffer = nullptr;
    int acquireFence = -1;
    CachedTextureBo texBo;
    bool bufferDirty = true;
    bool texBoValid = false;
    uint32_t texFmt = VITA_TEX_FMT_ABGR8888;
    bool damageValid = false;
    bool damageEmpty = false;
    hwc_rect_t damageRect{0, 0, 0, 0};
    int mappedFd = -1;
    ino_t mappedIno = 0;
    size_t mappedSize = 0;
    void* mappedPtr = nullptr;
    PrimeCacheSlot primeSlots[4]{};
    uint32_t nextPrimeEvict = 0;
};

class VitaHwcDevice {
public:
    hwc2_device_t base{};

    VitaHwcDevice() {
        memset(&base, 0, sizeof(base));
    }

    ~VitaHwcDevice() {
        shutdown();
    }

    bool init() {
        mDrmFd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        if (mDrmFd < 0) {
            ALOGE("Failed to open /dev/dri/card0: %s", strerror(errno));
            return false;
        }

        if (!initKms()) {
            ALOGE("KMS initialization failed");
            return false;
        }

        if (!initGpuResources()) {
            ALOGE("SGX543 GPU resource initialization failed");
            return false;
        }

        mVsyncThreadRunning = true;
        mVsyncThread = std::thread(&VitaHwcDevice::vsyncThreadLoop, this);

        ALOGI("Initialized hwcomposer.vita: %ux%u @ %uHz (crtc=%u conn=%u)",
              mWidth, mHeight, mRefreshHz, mCrtcId, mConnId);
        return true;
    }

    void shutdown() {
        {
            std::lock_guard<std::mutex> lk(mVsyncMutex);
            mVsyncThreadRunning = false;
            mVsyncEnabled = false;
        }
        mVsyncCv.notify_all();
        if (mVsyncThread.joinable()) {
            mVsyncThread.join();
        }

        waitPendingFlip();

        std::lock_guard<std::mutex> lk(mLock);
        for (auto& kv : mLayers) {
            if (kv.second.acquireFence >= 0) {
                close(kv.second.acquireFence);
                kv.second.acquireFence = -1;
            }
            unmapSrcCache(kv.second.mappedFd, kv.second.mappedIno,
                          kv.second.mappedSize, kv.second.mappedPtr);
            clearLayerPrimeCache(kv.second);
            destroyTextureBo(kv.second.texBo);
        }
        mLayers.clear();
        unmapSrcCache(mClientMappedFd, mClientMappedIno,
                      mClientMappedSize, mClientMappedPtr);
        destroyTextureBo(mClientTexBo);

        if (mClientFence >= 0) {
            close(mClientFence);
            mClientFence = -1;
        }

        if (mVtxMap && mVtxMap != MAP_FAILED) {
            munmap(mVtxMap, mVtxSize);
            mVtxMap = nullptr;
        }
        if (mVtxHandle != 0 && mDrmFd >= 0) {
            struct drm_gem_close cl{};
            cl.handle = mVtxHandle;
            xioctl(mDrmFd, DRM_IOCTL_GEM_CLOSE, &cl);
            mVtxHandle = 0;
        }

        for (int i = 0; i < 2; ++i) {
            if (mScanout[i].fb_id != 0 && mDrmFd >= 0) {
                xioctl(mDrmFd, DRM_IOCTL_MODE_RMFB, &mScanout[i].fb_id);
                mScanout[i].fb_id = 0;
            }
            if (mScanout[i].handle != 0 && mDrmFd >= 0) {
                struct drm_mode_destroy_dumb dd{};
                dd.handle = mScanout[i].handle;
                xioctl(mDrmFd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
                mScanout[i].handle = 0;
            }
        }

        if (mDrmFd >= 0) {
            close(mDrmFd);
            mDrmFd = -1;
        }
    }

    // HWC2 callbacks
    int32_t registerCallback(int32_t descriptor, hwc2_callback_data_t data,
                             hwc2_function_pointer_t pointer) {
        std::lock_guard<std::mutex> lk(mVsyncMutex);
        switch (descriptor) {
            case HWC2_CALLBACK_HOTPLUG: {
                auto cb = reinterpret_cast<HWC2_PFN_HOTPLUG>(pointer);
                mHotplugCallback = cb;
                mHotplugData = data;
                if (cb) {
                    cb(data, kPrimaryDisplayId, HWC2_CONNECTION_CONNECTED);
                }
                return HWC2_ERROR_NONE;
            }
            case HWC2_CALLBACK_VSYNC: {
                mVsyncCallback = reinterpret_cast<HWC2_PFN_VSYNC>(pointer);
                mVsyncData = data;
                return HWC2_ERROR_NONE;
            }
            case HWC2_CALLBACK_REFRESH: {
                mRefreshCallback = reinterpret_cast<HWC2_PFN_REFRESH>(pointer);
                mRefreshData = data;
                return HWC2_ERROR_NONE;
            }
            default:
                return HWC2_ERROR_BAD_PARAMETER;
        }
    }

    int32_t getDisplayName(hwc2_display_t display, uint32_t* outSize, char* outName) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        static constexpr char kName[] = "PlayStation Vita Display";
        uint32_t len = sizeof(kName) - 1U;
        if (!outName) {
            *outSize = len;
        } else {
            uint32_t copyLen = std::min(*outSize, len);
            memcpy(outName, kName, copyLen);
            *outSize = copyLen;
        }
        return HWC2_ERROR_NONE;
    }

    int32_t getDisplayType(hwc2_display_t display, int32_t* outType) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        *outType = HWC2_DISPLAY_TYPE_PHYSICAL;
        return HWC2_ERROR_NONE;
    }

    int32_t getDisplayConfigs(hwc2_display_t display, uint32_t* outNumConfigs,
                              hwc2_config_t* outConfigs) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        if (!outConfigs) {
            *outNumConfigs = 1;
        } else if (*outNumConfigs >= 1) {
            outConfigs[0] = kDefaultConfigId;
            *outNumConfigs = 1;
        }
        return HWC2_ERROR_NONE;
    }

    int32_t getDisplayAttribute(hwc2_display_t display, hwc2_config_t config,
                                int32_t attribute, int32_t* outValue) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        if (config != kDefaultConfigId) return HWC2_ERROR_BAD_CONFIG;
        switch (attribute) {
            case HWC2_ATTRIBUTE_WIDTH:
                *outValue = static_cast<int32_t>(mWidth);
                return HWC2_ERROR_NONE;
            case HWC2_ATTRIBUTE_HEIGHT:
                *outValue = static_cast<int32_t>(mHeight);
                return HWC2_ERROR_NONE;
            case HWC2_ATTRIBUTE_VSYNC_PERIOD:
                *outValue = static_cast<int32_t>(1000000000ULL / (mRefreshHz ? mRefreshHz : 60U));
                return HWC2_ERROR_NONE;
            case HWC2_ATTRIBUTE_DPI_X:
                *outValue = static_cast<int32_t>(mDpiX * 1000.0f);
                return HWC2_ERROR_NONE;
            case HWC2_ATTRIBUTE_DPI_Y:
                *outValue = static_cast<int32_t>(mDpiY * 1000.0f);
                return HWC2_ERROR_NONE;
            default:
                return HWC2_ERROR_BAD_PARAMETER;
        }
    }

    int32_t setVsyncEnabled(hwc2_display_t display, int32_t enabled) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        if (enabled != HWC2_VSYNC_ENABLE && enabled != HWC2_VSYNC_DISABLE) {
            return HWC2_ERROR_BAD_PARAMETER;
        }
        {
            std::lock_guard<std::mutex> lk(mVsyncMutex);
            mVsyncEnabled = (enabled == HWC2_VSYNC_ENABLE);
        }
        mVsyncCv.notify_all();
        return HWC2_ERROR_NONE;
    }

    static void writeDisplaySleep(bool off) {
        int fd = open("/sys/bus/platform/devices/e5020000.display/sleep_mode", O_WRONLY);
        if (fd >= 0) {
            const char* val = off ? "1" : "0";
            ssize_t n = write(fd, val, 1);
            (void)n;
            close(fd);
        }
    }

    int32_t setPowerMode(hwc2_display_t display, int32_t mode) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        switch (mode) {
            case HWC2_POWER_MODE_OFF:
                mDisplayOff = true;
                writeDisplaySleep(true);
                return HWC2_ERROR_NONE;
            case HWC2_POWER_MODE_ON:
                mDisplayOff = false;
                writeDisplaySleep(false);
                return HWC2_ERROR_NONE;
            case HWC2_POWER_MODE_DOZE:
            case HWC2_POWER_MODE_DOZE_SUSPEND:
                return HWC2_ERROR_NONE;
            default:
                return HWC2_ERROR_BAD_PARAMETER;
        }
    }

    int32_t getClientTargetSupport(hwc2_display_t display, uint32_t width, uint32_t height,
                                   int32_t format, int32_t dataspace) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        if (width != mWidth || height != mHeight) return HWC2_ERROR_UNSUPPORTED;
        if (format != HAL_PIXEL_FORMAT_RGBA_8888 &&
            format != HAL_PIXEL_FORMAT_RGBX_8888 &&
            format != HAL_PIXEL_FORMAT_BGRA_8888) {
            return HWC2_ERROR_UNSUPPORTED;
        }
        if (dataspace != HAL_DATASPACE_UNKNOWN && dataspace != HAL_DATASPACE_SRGB_LINEAR &&
            dataspace != HAL_DATASPACE_SRGB) {
            return HWC2_ERROR_UNSUPPORTED;
        }
        return HWC2_ERROR_NONE;
    }

    int32_t setClientTarget(hwc2_display_t display, buffer_handle_t target,
                            int32_t acquireFence, int32_t /*dataspace*/,
                            hwc_region_t /*damage*/) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        std::lock_guard<std::mutex> lk(mLock);
        if (mClientFence >= 0) {
            close(mClientFence);
        }
        mClientTarget = target;
        mClientFence = acquireFence;
        mClientDirty = true;
        return HWC2_ERROR_NONE;
    }

    int32_t setLayerBuffer(hwc2_display_t display, hwc2_layer_t layerId,
                           buffer_handle_t buffer, int32_t acquireFence) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        std::lock_guard<std::mutex> lk(mLock);
        VitaLayer* l = findLayerLocked(layerId);
        if (!l) {
            if (acquireFence >= 0) close(acquireFence);
            return HWC2_ERROR_BAD_LAYER;
        }
        if (l->acquireFence >= 0) close(l->acquireFence);
        l->buffer = buffer;
        l->acquireFence = acquireFence;
        l->bufferDirty = true;
        return HWC2_ERROR_NONE;
    }

    int32_t setLayerSurfaceDamage(hwc2_display_t display, hwc2_layer_t layerId,
                                  hwc_region_t damage) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        std::lock_guard<std::mutex> lk(mLock);
        VitaLayer* l = findLayerLocked(layerId);
        if (!l) return HWC2_ERROR_BAD_LAYER;
        if (damage.numRects == 0 || !damage.rects) {
            l->damageValid = false;
            l->damageEmpty = false;
        } else if (damage.numRects == 1 &&
                   damage.rects[0].left == 0 && damage.rects[0].top == 0 &&
                   damage.rects[0].right == 0 && damage.rects[0].bottom == 0) {
            l->damageValid = true;
            l->damageEmpty = true;
        } else {
            bool hasNonEmpty = false;
            hwc_rect_t u{0, 0, 0, 0};
            for (size_t i = 0; i < damage.numRects; ++i) {
                const hwc_rect_t& r = damage.rects[i];
                if (r.right <= r.left || r.bottom <= r.top) continue;
                if (!hasNonEmpty) {
                    u = r;
                    hasNonEmpty = true;
                } else {
                    u.left = std::min(u.left, r.left);
                    u.top = std::min(u.top, r.top);
                    u.right = std::max(u.right, r.right);
                    u.bottom = std::max(u.bottom, r.bottom);
                }
            }
            l->damageValid = true;
            l->damageEmpty = !hasNonEmpty;
            l->damageRect = u;
        }
        return HWC2_ERROR_NONE;
    }

    int32_t createLayer(hwc2_display_t display, hwc2_layer_t* outLayer) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        std::lock_guard<std::mutex> lk(mLock);
        hwc2_layer_t id = mNextLayerId++;
        VitaLayer layer;
        layer.id = id;
        mLayers[id] = layer;
        *outLayer = id;
        return HWC2_ERROR_NONE;
    }

    int32_t destroyLayer(hwc2_display_t display, hwc2_layer_t layerId) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        std::lock_guard<std::mutex> lk(mLock);
        auto it = mLayers.find(layerId);
        if (it == mLayers.end()) return HWC2_ERROR_BAD_LAYER;
        if (it->second.acquireFence >= 0) {
            close(it->second.acquireFence);
        }
        unmapSrcCache(it->second.mappedFd, it->second.mappedIno,
                      it->second.mappedSize, it->second.mappedPtr);
        clearLayerPrimeCache(it->second);
        destroyTextureBo(it->second.texBo);
        mLayers.erase(it);
        return HWC2_ERROR_NONE;
    }

    VitaLayer* findLayerLocked(hwc2_layer_t layerId) {
        auto it = mLayers.find(layerId);
        return (it != mLayers.end()) ? &it->second : nullptr;
    }

    int32_t validateDisplay(hwc2_display_t display, uint32_t* outNumTypes,
                            uint32_t* outNumRequests) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        std::lock_guard<std::mutex> lk(mLock);
        mChangedLayers.clear();

        for (auto& kv : mLayers) {
            VitaLayer& layer = kv.second;
            int32_t targetType = HWC2_COMPOSITION_CLIENT;

            if (layer.compositionType == HWC2_COMPOSITION_SOLID_COLOR) {
                targetType = HWC2_COMPOSITION_SOLID_COLOR;
            } else if ((layer.compositionType == HWC2_COMPOSITION_DEVICE ||
                        layer.compositionType == HWC2_COMPOSITION_CURSOR ||
                        layer.compositionType == HWC2_COMPOSITION_CLIENT) &&
                       layer.transform == 0 &&
                       canComposeBuffer(layer.buffer)) {
                targetType = HWC2_COMPOSITION_DEVICE;
            }

            layer.validatedType = targetType;
            if (targetType != layer.compositionType) {
                mChangedLayers.push_back(layer.id);
            }
        }

        *outNumTypes = static_cast<uint32_t>(mChangedLayers.size());
        *outNumRequests = 0;
        return mChangedLayers.empty() ? HWC2_ERROR_NONE : HWC2_ERROR_HAS_CHANGES;
    }

    int32_t getChangedCompositionTypes(hwc2_display_t display, uint32_t* outNumElements,
                                         hwc2_layer_t* outLayers, int32_t* outTypes) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        std::lock_guard<std::mutex> lk(mLock);
        uint32_t count = static_cast<uint32_t>(mChangedLayers.size());
        if (!outLayers || !outTypes) {
            *outNumElements = count;
            return HWC2_ERROR_NONE;
        }
        uint32_t n = std::min(*outNumElements, count);
        for (uint32_t i = 0; i < n; ++i) {
            hwc2_layer_t id = mChangedLayers[i];
            outLayers[i] = id;
            auto it = mLayers.find(id);
            outTypes[i] = (it != mLayers.end()) ? it->second.validatedType : HWC2_COMPOSITION_CLIENT;
        }
        *outNumElements = n;
        return HWC2_ERROR_NONE;
    }

    int32_t acceptDisplayChanges(hwc2_display_t display) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        std::lock_guard<std::mutex> lk(mLock);
        for (auto& kv : mLayers) {
            kv.second.compositionType = kv.second.validatedType;
        }
        mChangedLayers.clear();
        return HWC2_ERROR_NONE;
    }

    int32_t presentDisplay(hwc2_display_t display, int32_t* outPresentFence) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        std::lock_guard<std::mutex> lk(mLock);

        *outPresentFence = -1;

        if (mClientFence >= 0) {
            sync_wait(mClientFence, 1000);
            close(mClientFence);
            mClientFence = -1;
        }

        std::vector<VitaLayer*> sorted;
        sorted.reserve(mLayers.size());
        bool hasClientLayers = false;
        for (auto& kv : mLayers) {
            if (kv.second.acquireFence >= 0) {
                sync_wait(kv.second.acquireFence, 1000);
                close(kv.second.acquireFence);
                kv.second.acquireFence = -1;
            }
            if (kv.second.validatedType == HWC2_COMPOSITION_CLIENT) {
                hasClientLayers = true;
            }
            sorted.push_back(&kv.second);
        }

        std::sort(sorted.begin(), sorted.end(),
                  [](const VitaLayer* a, const VitaLayer* b) { return a->zOrder < b->zOrder; });

        if (mDisplayOff) {
            return HWC2_ERROR_NONE;
        }

        if (!mCrtcSet && sorted.empty()) {
            return HWC2_ERROR_NONE;
        }

        const int backIdx = 1 - mFrontIdx;
        std::vector<drm_vita_3d_cmd> cmds;
        cmds.reserve(sorted.size() + 1U);

        uint32_t vtxOffset = 0U;
        uint32_t idxOffset = 32U * 1024U; // Second half of 64 KB pool for indices

        auto emitQuad = [&](float dx0, float dy0, float dx1, float dy1,
                            float u0, float v0, float u1, float v1,
                            float cr, float cg, float cb, float ca,
                            const CachedTextureBo* tex, uint32_t texFmt,
                            uint32_t flags, const float fragRgba[4]) -> bool {
            if (cmds.size() >= kMaxSceneCmds) return false;
            if (vtxOffset + 4U * sizeof(drm_vita_3d_vertex) > 32U * 1024U) return false;
            if (idxOffset + 6U * sizeof(uint16_t) > mVtxSize) return false;

            const float nx0 = (2.0f * dx0 / static_cast<float>(mWidth)) - 1.0f;
            const float nx1 = (2.0f * dx1 / static_cast<float>(mWidth)) - 1.0f;
            const float ny0 = 1.0f - (2.0f * dy0 / static_cast<float>(mHeight));
            const float ny1 = 1.0f - (2.0f * dy1 / static_cast<float>(mHeight));

            drm_vita_3d_vertex verts[4]{};
            const float xs[4] = {nx0, nx1, nx1, nx0};
            const float ys[4] = {ny0, ny0, ny1, ny1};
            const float us[4] = {u0, u1, u1, u0};
            const float vs[4] = {v0, v0, v1, v1};

            for (int i = 0; i < 4; ++i) {
                verts[i].x = f2u(xs[i]);
                verts[i].y = f2u(ys[i]);
                verts[i].z = f2u(0.0f);
                verts[i].r = f2u(cr);
                verts[i].g = f2u(cg);
                verts[i].b = f2u(cb);
                verts[i].a = f2u(ca);
                verts[i].u = f2u(us[i]);
                verts[i].v = f2u(vs[i]);
            }

            uint8_t* pool = static_cast<uint8_t*>(mVtxMap);
            memcpy(pool + vtxOffset, verts, sizeof(verts));

            const uint16_t indices[6] = {0, 1, 2, 0, 2, 3};
            memcpy(pool + idxOffset, indices, sizeof(indices));

            drm_vita_3d_cmd cmd{};
            cmd.vbo_handle = mVtxHandle;
            cmd.vbo_offset = vtxOffset;
            cmd.vtx_stride = sizeof(drm_vita_3d_vertex);
            cmd.num_vertices = 4;
            cmd.ibo_handle = mVtxHandle;
            cmd.ibo_offset = idxOffset;
            cmd.num_indices = 6;
            cmd.flags = flags;
            if (tex && tex->handle != 0) {
                cmd.tex_handle = tex->handle;
                cmd.tex_offset = 0;
                cmd.tex_stride = tex->tex_stride;
                cmd.tex_width = tex->width;
                cmd.tex_height = tex->height;
                cmd.tex_fmt = texFmt;
            }
            cmd.vp_x = 0;
            cmd.vp_y = 0;
            cmd.vp_w = static_cast<uint16_t>(mWidth);
            cmd.vp_h = static_cast<uint16_t>(mHeight);
            for (int i = 0; i < 4; ++i) {
                cmd.frag_rgba[i] = f2u(fragRgba[i]);
            }
            // Identity 4x4 MVP
            cmd.mvp[0] = f2u(1.0f);
            cmd.mvp[5] = f2u(1.0f);
            cmd.mvp[10] = f2u(1.0f);
            cmd.mvp[15] = f2u(1.0f);

            cmds.push_back(cmd);
            vtxOffset += 4U * sizeof(drm_vita_3d_vertex);
            idxOffset += 6U * sizeof(uint16_t);
            return true;
        };

        if (hasClientLayers && canComposeBuffer(mClientTarget)) {
            bool ok = true;
            if (mClientDirty || !mClientTexValid) {
                const hwc_rect_t noDamage{0, 0, 0, 0};
                ok = uploadBufferToBo(mClientTarget, mClientTexBo, &mClientTexValid,
                                      &mClientTexFmt, false, false, noDamage,
                                      mClientMappedFd, mClientMappedIno,
                                      mClientMappedSize, mClientMappedPtr);
                if (ok) {
                    mClientDirty = false;
                }
            }
            if (ok && mClientTexValid) {
                const float frag[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                emitQuad(0.0f, 0.0f, static_cast<float>(mWidth), static_cast<float>(mHeight),
                         0.0f, 0.0f, 1.0f, 1.0f,
                         1.0f, 1.0f, 1.0f, 1.0f,
                         &mClientTexBo, mClientTexFmt,
                         VITA_3D_CMD_TEXTURE_EN | VITA_3D_CMD_TEX_LINEAR | VITA_3D_CMD_TEX_CLAMP,
                         frag);
            }
        }

        size_t startIdx = 0U;
        if (!hasClientLayers && !sorted.empty()) {
            for (size_t idx = sorted.size(); idx > 0U; --idx) {
                const VitaLayer* layer = sorted[idx - 1U];
                if (layer->displayFrame.left > 0 || layer->displayFrame.top > 0 ||
                    layer->displayFrame.right < static_cast<int32_t>(mWidth) ||
                    layer->displayFrame.bottom < static_cast<int32_t>(mHeight) ||
                    layer->planeAlpha < 0.999f) {
                    continue;
                }
                bool isOpaque = false;
                if (layer->validatedType == HWC2_COMPOSITION_SOLID_COLOR) {
                    isOpaque = (layer->color.a == 255U);
                } else if (layer->validatedType == HWC2_COMPOSITION_DEVICE &&
                           canComposeBuffer(layer->buffer)) {
                    const auto* hnd = reinterpret_cast<const private_handle_t*>(layer->buffer);
                    isOpaque = (layer->blendMode == HWC2_BLEND_MODE_NONE ||
                                hnd->format == HAL_PIXEL_FORMAT_RGBX_8888 ||
                                hnd->format == HAL_PIXEL_FORMAT_RGB_565 ||
                                isYuv420Format(hnd->format));
                }
                if (isOpaque) {
                    startIdx = idx - 1U;
                    break;
                }
            }
        }

        for (size_t idx = startIdx; idx < sorted.size(); ++idx) {
            VitaLayer* layer = sorted[idx];
            if (layer->validatedType == HWC2_COMPOSITION_CLIENT) {
                continue;
            }
            const float dx0 = static_cast<float>(layer->displayFrame.left);
            const float dy0 = static_cast<float>(layer->displayFrame.top);
            const float dx1 = static_cast<float>(layer->displayFrame.right);
            const float dy1 = static_cast<float>(layer->displayFrame.bottom);
            if (dx1 <= dx0 || dy1 <= dy0) continue;

            if (layer->validatedType == HWC2_COMPOSITION_SOLID_COLOR) {
                const float r = static_cast<float>(layer->color.r) / 255.0f;
                const float g = static_cast<float>(layer->color.g) / 255.0f;
                const float b = static_cast<float>(layer->color.b) / 255.0f;
                const float a = (static_cast<float>(layer->color.a) / 255.0f) * layer->planeAlpha;
                if (a <= 0.0f) continue;
                const uint32_t flags = (a < 0.999f)
                    ? (VITA_3D_CMD_ALPHA_BLEND | (VITA_3D_BLEND_ALPHA << VITA_3D_CMD_BLEND_MODE_SHIFT))
                    : 0U;
                const float frag[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                emitQuad(dx0, dy0, dx1, dy1,
                         0.0f, 0.0f, 1.0f, 1.0f,
                         r, g, b, a,
                         nullptr, 0U, flags, frag);
                continue;
            }

            if (layer->validatedType == HWC2_COMPOSITION_DEVICE &&
                canComposeBuffer(layer->buffer)) {
                const auto* hnd = reinterpret_cast<const private_handle_t*>(layer->buffer);
                CachedTextureBo primeBo{};
                const CachedTextureBo* activeBo = &layer->texBo;
                uint32_t texFmt = layer->texFmt;

                bool usedPrime = false;
                if ((hnd->flags & private_handle_t::PRIV_FLAGS_VITA_PRIME) != 0 &&
                    bytesPerPixelForFormat(hnd->format) == 4U) {
                    const uint32_t primeHandle = importLayerPrimeCached(*layer, hnd->fd);
                    if (primeHandle != 0U) {
                        const uint32_t bpp = bytesPerPixelForFormat(hnd->format);
                        if (layer->texBo.handle != 0) {
                            destroyTextureBo(layer->texBo);
                            layer->texBoValid = false;
                        }
                        primeBo.handle = primeHandle;
                        primeBo.width = static_cast<uint32_t>(hnd->width);
                        primeBo.height = static_cast<uint32_t>(hnd->height);
                        primeBo.tex_stride = static_cast<uint32_t>(hnd->stride) * bpp;
                        primeBo.bpp = bpp;
                        primeBo.is_dram = false;
                        activeBo = &primeBo;
                        if (hnd->format == HAL_PIXEL_FORMAT_RGB_565) {
                            texFmt = VITA_PTLA_FMT_RGB565;
                        } else if (hnd->format == HAL_PIXEL_FORMAT_BGRA_8888) {
                            texFmt = VITA_PTLA_FMT_ARGB8888;
                        } else {
                            texFmt = VITA_TEX_FMT_ABGR8888;
                        }
                        layer->bufferDirty = false;
                        layer->damageValid = false;
                        layer->damageEmpty = false;
                        usedPrime = true;

                        static bool s_logged_hwc_prime = false;
                        if (!s_logged_hwc_prime) {
                            s_logged_hwc_prime = true;
                            ALOGI("hwcomposer.vita: zero-copy CDRAM PRIME compositing active");
                        }
                    }
                }

                if (!usedPrime) {
                    if (layer->bufferDirty || !layer->texBoValid) {
                        if (!uploadBufferToBo(layer->buffer, layer->texBo, &layer->texBoValid,
                                              &layer->texFmt, layer->damageValid, layer->damageEmpty,
                                              layer->damageRect, layer->mappedFd, layer->mappedIno,
                                              layer->mappedSize, layer->mappedPtr)) {
                            continue;
                        }
                        layer->bufferDirty = false;
                        layer->damageValid = false;
                        layer->damageEmpty = false;
                    }
                    texFmt = layer->texFmt;
                }

                const float tw = static_cast<float>(activeBo->width);
                const float th = static_cast<float>(activeBo->height);
                float u0 = (layer->sourceCrop.right > layer->sourceCrop.left)
                               ? (layer->sourceCrop.left / tw)
                               : 0.0f;
                float v0 = (layer->sourceCrop.bottom > layer->sourceCrop.top)
                               ? (layer->sourceCrop.top / th)
                               : 0.0f;
                float u1 = (layer->sourceCrop.right > layer->sourceCrop.left)
                               ? (layer->sourceCrop.right / tw)
                               : 1.0f;
                float v1 = (layer->sourceCrop.bottom > layer->sourceCrop.top)
                               ? (layer->sourceCrop.bottom / th)
                               : 1.0f;
                const auto clamp01 = [](float v) {
                    return std::max(0.0f, std::min(1.0f, v));
                };
                u0 = clamp01(u0);
                v0 = clamp01(v0);
                u1 = clamp01(u1);
                v1 = clamp01(v1);

                const bool isOpaqueFmt = (hnd->format == HAL_PIXEL_FORMAT_RGBX_8888 ||
                                          hnd->format == HAL_PIXEL_FORMAT_RGB_565);

                uint32_t flags = VITA_3D_CMD_TEXTURE_EN | VITA_3D_CMD_TEX_LINEAR | VITA_3D_CMD_TEX_CLAMP;
                float frag[4] = {1.0f, 1.0f, 1.0f, layer->planeAlpha};

                if (layer->blendMode == HWC2_BLEND_MODE_NONE ||
                    (isOpaqueFmt && layer->planeAlpha >= 0.999f)) {
                    if (layer->planeAlpha < 0.999f) {
                        flags |= VITA_3D_CMD_ALPHA_BLEND |
                                 (VITA_3D_BLEND_ALPHA << VITA_3D_CMD_BLEND_MODE_SHIFT);
                    }
                } else if (layer->blendMode == HWC2_BLEND_MODE_COVERAGE) {
                    flags |= VITA_3D_CMD_ALPHA_BLEND |
                             (VITA_3D_BLEND_ALPHA << VITA_3D_CMD_BLEND_MODE_SHIFT);
                } else {
                    // HWC2_BLEND_MODE_PREMULTIPLIED
                    flags |= VITA_3D_CMD_ALPHA_BLEND | VITA_3D_CMD_CUSTOM_FRAG;
                    frag[0] = layer->planeAlpha;
                    frag[1] = layer->planeAlpha;
                    frag[2] = layer->planeAlpha;
                    frag[3] = layer->planeAlpha;
                }

                emitQuad(dx0, dy0, dx1, dy1, u0, v0, u1, v1,
                         1.0f, 1.0f, 1.0f, 1.0f,
                         activeBo, texFmt, flags, frag);
            }
        }

        waitPendingFlip();

        if (!cmds.empty()) {
            struct drm_vita_submit_3d submit{};
            submit.cmds_ptr = reinterpret_cast<uint64_t>(cmds.data());
            submit.usse_frag_ptr = reinterpret_cast<uint64_t>(kUssePremultBlend);
            submit.num_cmds = static_cast<uint32_t>(cmds.size());
            submit.usse_frag_dwords = 24U;
            submit.dst_handle = mScanout[backIdx].handle;
            submit.dst_offset = 0U;
            submit.dst_stride = mScanout[backIdx].pitch;
            submit.dst_fmt = VITA_PTLA_FMT_ARGB8888;
            submit.width = mWidth;
            submit.height = mHeight;
            submit.clear_depth = f2u(1.0f);
            submit.clear_rgba[0] = f2u(0.0f);
            submit.clear_rgba[1] = f2u(0.0f);
            submit.clear_rgba[2] = f2u(0.0f);
            submit.clear_rgba[3] = f2u(1.0f);

            if (xioctl(mDrmFd, DRM_IOCTL_VITA_SUBMIT_3D, &submit) < 0) {
                ALOGE("DRM_IOCTL_VITA_SUBMIT_3D failed (%zu cmds): %s",
                      cmds.size(), strerror(errno));
            }
        } else {
            clearScanout(mScanout[backIdx]);
        }

        flipScanout(backIdx);
        return HWC2_ERROR_NONE;
    }

    int32_t getReleaseFences(hwc2_display_t display, uint32_t* outNumElements,
                           hwc2_layer_t* /*outLayers*/, int32_t* /*outFences*/) {
        if (display != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
        *outNumElements = 0;
        return HWC2_ERROR_NONE;
    }

    uint32_t width() const { return mWidth; }
    uint32_t height() const { return mHeight; }

private:
    int mDrmFd = -1;
    uint32_t mConnId = 0;
    uint32_t mCrtcId = 0;
    drm_mode_modeinfo mMode{};
    uint32_t mWidth = 960;
    uint32_t mHeight = 544;
    uint32_t mRefreshHz = 60;
    float mDpiX = 221.0f;
    float mDpiY = 221.0f;

    ScanoutBuffer mScanout[2]{};
    int mFrontIdx = 0;
    bool mCrtcSet = false;

    uint32_t mVtxHandle = 0;
    uint64_t mVtxSize = 0;
    void* mVtxMap = nullptr;

    std::mutex mLock;
    std::map<hwc2_layer_t, VitaLayer> mLayers;
    std::unordered_map<uint32_t, int> mPrimeHandleRefs;
    std::vector<hwc2_layer_t> mChangedLayers;
    hwc2_layer_t mNextLayerId = 1;

    buffer_handle_t mClientTarget = nullptr;
    int mClientFence = -1;
    CachedTextureBo mClientTexBo;
    bool mClientDirty = true;
    bool mClientTexValid = false;
    bool mDisplayOff = false;
    uint32_t mClientTexFmt = VITA_TEX_FMT_ABGR8888;
    int mClientMappedFd = -1;
    ino_t mClientMappedIno = 0;
    size_t mClientMappedSize = 0;
    void* mClientMappedPtr = nullptr;
    bool mFlipPending = false;

    std::mutex mVsyncMutex;
    std::condition_variable mVsyncCv;
    std::thread mVsyncThread;
    bool mVsyncThreadRunning = false;
    bool mVsyncEnabled = false;
    HWC2_PFN_VSYNC mVsyncCallback = nullptr;
    hwc2_callback_data_t mVsyncData = nullptr;
    HWC2_PFN_HOTPLUG mHotplugCallback = nullptr;
    hwc2_callback_data_t mHotplugData = nullptr;
    HWC2_PFN_REFRESH mRefreshCallback = nullptr;
    hwc2_callback_data_t mRefreshData = nullptr;

    uint32_t acquirePrimeHandle(int fd) {
        if (fd < 0 || mDrmFd < 0) return 0U;
        struct drm_prime_handle imp{};
        imp.fd = fd;
        if (xioctl(mDrmFd, DRM_IOCTL_PRIME_FD_TO_HANDLE, &imp) < 0 || imp.handle == 0U) {
            return 0U;
        }
        mPrimeHandleRefs[imp.handle] += 1;
        return imp.handle;
    }

    void releasePrimeHandle(uint32_t handle) {
        if (handle == 0U) return;
        auto it = mPrimeHandleRefs.find(handle);
        if (it != mPrimeHandleRefs.end()) {
            if (--it->second > 0) {
                return;
            }
            mPrimeHandleRefs.erase(it);
        }
        if (mDrmFd >= 0) {
            struct drm_gem_close cl{};
            cl.handle = handle;
            xioctl(mDrmFd, DRM_IOCTL_GEM_CLOSE, &cl);
        }
    }

    void clearLayerPrimeCache(VitaLayer& layer) {
        for (int i = 0; i < 4; ++i) {
            if (layer.primeSlots[i].handle != 0U) {
                releasePrimeHandle(layer.primeSlots[i].handle);
            }
            layer.primeSlots[i] = PrimeCacheSlot{};
        }
        layer.nextPrimeEvict = 0;
    }

    uint32_t importLayerPrimeCached(VitaLayer& layer, int fd) {
        if (fd < 0) return 0U;
        struct stat st{};
        if (fstat(fd, &st) != 0) return 0U;
        for (int i = 0; i < 4; ++i) {
            if (layer.primeSlots[i].handle != 0U &&
                layer.primeSlots[i].fd == fd &&
                layer.primeSlots[i].ino == st.st_ino) {
                return layer.primeSlots[i].handle;
            }
        }
        const uint32_t h = acquirePrimeHandle(fd);
        if (h == 0U) return 0U;
        int slot = -1;
        for (int i = 0; i < 4; ++i) {
            if (layer.primeSlots[i].handle == 0U) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            slot = static_cast<int>(layer.nextPrimeEvict++ & 3U);
            if (layer.primeSlots[slot].handle != 0U) {
                releasePrimeHandle(layer.primeSlots[slot].handle);
            }
        }
        layer.primeSlots[slot].fd = fd;
        layer.primeSlots[slot].ino = st.st_ino;
        layer.primeSlots[slot].handle = h;
        return h;
    }

    bool initKms() {
        struct drm_mode_card_res res{};
        if (xioctl(mDrmFd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
            ALOGE("DRM_IOCTL_MODE_GETRESOURCES failed: %s", strerror(errno));
            return false;
        }
        std::vector<uint32_t> conns(res.count_connectors);
        std::vector<uint32_t> crtcs(res.count_crtcs);
        std::vector<uint32_t> encs(res.count_encoders);
        res.connector_id_ptr = reinterpret_cast<uint64_t>(conns.data());
        res.crtc_id_ptr = reinterpret_cast<uint64_t>(crtcs.data());
        res.encoder_id_ptr = reinterpret_cast<uint64_t>(encs.data());
        if (xioctl(mDrmFd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
            ALOGE("DRM_IOCTL_MODE_GETRESOURCES (2) failed: %s", strerror(errno));
            return false;
        }

        bool found = false;
        for (uint32_t cid : conns) {
            struct drm_mode_get_connector conn{};
            conn.connector_id = cid;
            if (xioctl(mDrmFd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0) continue;
            if (conn.count_modes == 0) continue;

            std::vector<drm_mode_modeinfo> modes(conn.count_modes);
            std::vector<uint32_t> props(conn.count_props);
            std::vector<uint64_t> propVals(conn.count_props);
            std::vector<uint32_t> connEncs(conn.count_encoders);
            conn.modes_ptr = reinterpret_cast<uint64_t>(modes.data());
            conn.props_ptr = reinterpret_cast<uint64_t>(props.data());
            conn.prop_values_ptr = reinterpret_cast<uint64_t>(propVals.data());
            conn.encoders_ptr = reinterpret_cast<uint64_t>(connEncs.data());
            if (xioctl(mDrmFd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0) continue;

            // Prefer connected connector (connection == 1), fallback to first with modes
            if (found && conn.connection != 1) continue;

            uint32_t crtcId = 0;
            if (conn.encoder_id != 0) {
                struct drm_mode_get_encoder enc{};
                enc.encoder_id = conn.encoder_id;
                if (xioctl(mDrmFd, DRM_IOCTL_MODE_GETENCODER, &enc) == 0 && enc.crtc_id != 0) {
                    crtcId = enc.crtc_id;
                }
            }
            if (crtcId == 0 && !crtcs.empty()) {
                crtcId = crtcs[0];
            }
            if (crtcId == 0) continue;

            mConnId = cid;
            mCrtcId = crtcId;
            mMode = modes[0];
            for (const auto& m : modes) {
                if (m.type & DRM_MODE_TYPE_PREFERRED) {
                    mMode = m;
                    break;
                }
            }
            mWidth = mMode.hdisplay ? mMode.hdisplay : 960;
            mHeight = mMode.vdisplay ? mMode.vdisplay : 544;
            mRefreshHz = mMode.vrefresh ? mMode.vrefresh : 60;
            if (conn.mm_width > 0 && conn.mm_height > 0) {
                mDpiX = static_cast<float>(mWidth) * 25.4f / static_cast<float>(conn.mm_width);
                mDpiY = static_cast<float>(mHeight) * 25.4f / static_cast<float>(conn.mm_height);
            }
            found = true;
            if (conn.connection == 1) break;
        }

        if (!found) {
            ALOGE("No usable DRM connector/CRTC found");
            return false;
        }

        for (int i = 0; i < 2; ++i) {
            struct drm_mode_create_dumb cd{};
            cd.width = mWidth;
            cd.height = mHeight;
            cd.bpp = 32;
            if (xioctl(mDrmFd, DRM_IOCTL_MODE_CREATE_DUMB, &cd) < 0) {
                ALOGE("CREATE_DUMB[%d] failed: %s", i, strerror(errno));
                return false;
            }
            mScanout[i].handle = cd.handle;
            mScanout[i].pitch = cd.pitch;
            mScanout[i].size = cd.size;

            struct drm_mode_fb_cmd fb{};
            fb.width = mWidth;
            fb.height = mHeight;
            fb.pitch = cd.pitch;
            fb.bpp = 32;
            fb.depth = 24;
            fb.handle = cd.handle;
            if (xioctl(mDrmFd, DRM_IOCTL_MODE_ADDFB, &fb) < 0) {
                ALOGE("ADDFB[%d] failed: %s", i, strerror(errno));
                return false;
            }
            mScanout[i].fb_id = fb.fb_id;
            clearScanout(mScanout[i]);
        }

        return true;
    }

    bool initGpuResources() {
        struct drm_vita_gem_create gem{};
        gem.size = kVertexPoolBytes;
        gem.align = 4096U;
        gem.flags = 0U;
        if (xioctl(mDrmFd, DRM_IOCTL_VITA_GEM_CREATE, &gem) < 0) {
            ALOGE("VITA_GEM_CREATE vertex pool failed: %s", strerror(errno));
            return false;
        }
        mVtxHandle = gem.handle;
        mVtxSize = gem.size;
        mVtxMap = mmap(nullptr, mVtxSize, PROT_READ | PROT_WRITE, MAP_SHARED,
                       mDrmFd, static_cast<off_t>(gem.mmap_offset));
        if (mVtxMap == MAP_FAILED) {
            ALOGE("mmap vertex pool failed: %s", strerror(errno));
            mVtxMap = nullptr;
            return false;
        }

        struct drm_vita_set_gpu_clk clk{};
        clk.target_mhz = 222U;
        clk.flags = VITA_GPU_CLK_AUTO_RESTORE;
        if (xioctl(mDrmFd, DRM_IOCTL_VITA_SET_GPU_CLK, &clk) < 0) {
            ALOGW("VITA_SET_GPU_CLK(222MHz) failed: %s", strerror(errno));
        } else {
            ALOGI("SGX543 GPU clock boosted to %u MHz (XBAR %u MHz)",
                  clk.actual_mhz, clk.xbar_mhz);
        }
        return true;
    }

    void clearScanout(const ScanoutBuffer& buf) {
        struct drm_vita_ptla_fill pf{};
        pf.dst_handle = buf.handle;
        pf.dst_offset = 0;
        pf.dst_stride = buf.pitch;
        pf.fmt = VITA_PTLA_FMT_ARGB8888;
        pf.dx = 0;
        pf.dy = 0;
        pf.width = mWidth;
        pf.height = mHeight;
        pf.color = 0xFF000000U;
        xioctl(mDrmFd, DRM_IOCTL_VITA_PTLA_FILL, &pf);
    }

    void waitPendingFlip() {
        if (!mFlipPending || mDrmFd < 0) return;
        struct pollfd pfd{};
        pfd.fd = mDrmFd;
        pfd.events = POLLIN;
        if (poll(&pfd, 1, 100) > 0 && (pfd.revents & POLLIN)) {
            uint8_t evBuf[256];
            ssize_t n = read(mDrmFd, evBuf, sizeof(evBuf));
            (void)n;
        }
        mFlipPending = false;
    }

    void flipScanout(int backIdx) {
        if (!mCrtcSet) {
            struct drm_mode_crtc crtc{};
            crtc.crtc_id = mCrtcId;
            crtc.fb_id = mScanout[backIdx].fb_id;
            crtc.set_connectors_ptr = reinterpret_cast<uint64_t>(&mConnId);
            crtc.count_connectors = 1;
            crtc.mode = mMode;
            crtc.mode_valid = 1;
            if (xioctl(mDrmFd, DRM_IOCTL_MODE_SETCRTC, &crtc) == 0) {
                mCrtcSet = true;
                mFrontIdx = backIdx;
                int sfd = open("/dev/vita-splash.msg", O_WRONLY | O_TRUNC | O_CLOEXEC);
                if (sfd >= 0) {
                    const char exitMsg[] = "EXIT\n";
                    ssize_t wr = write(sfd, exitMsg, sizeof(exitMsg) - 1U);
                    (void)wr;
                    close(sfd);
                }
                property_set("vendor.vita.hwc.ready", "1");
            } else {
                ALOGE("Initial MODE_SETCRTC failed: %s", strerror(errno));
            }
            return;
        }

        struct drm_mode_crtc_page_flip flip{};
        flip.crtc_id = mCrtcId;
        flip.fb_id = mScanout[backIdx].fb_id;
        flip.flags = DRM_MODE_PAGE_FLIP_EVENT;
        flip.user_data = static_cast<uint64_t>(backIdx);
        if (xioctl(mDrmFd, DRM_IOCTL_MODE_PAGE_FLIP, &flip) == 0) {
            mFlipPending = true;
            mFrontIdx = backIdx;
            return;
        }

        // Fallback if page_flip is busy or unsupported
        struct drm_mode_crtc crtc{};
        crtc.crtc_id = mCrtcId;
        crtc.fb_id = mScanout[backIdx].fb_id;
        crtc.set_connectors_ptr = reinterpret_cast<uint64_t>(&mConnId);
        crtc.count_connectors = 1;
        crtc.mode = mMode;
        crtc.mode_valid = 1;
        if (xioctl(mDrmFd, DRM_IOCTL_MODE_SETCRTC, &crtc) == 0) {
            mFrontIdx = backIdx;
        }
    }

    static bool canComposeBuffer(buffer_handle_t buf) {
        if (!buf || private_handle_t::validate(buf) < 0) return false;
        const auto* hnd = reinterpret_cast<const private_handle_t*>(buf);
        if (hnd->width < 1 || hnd->width > 2048 || hnd->height < 1 || hnd->height > 2048) {
            return false;
        }
        return isYuv420Format(hnd->format) || bytesPerPixelForFormat(hnd->format) != 0U;
    }

    void destroyTextureBo(CachedTextureBo& bo) {
        if (bo.map && bo.map != MAP_FAILED && bo.size > 0) {
            munmap(bo.map, static_cast<size_t>(bo.size));
        }
        if (bo.handle != 0 && mDrmFd >= 0) {
            struct drm_gem_close cl{};
            cl.handle = bo.handle;
            xioctl(mDrmFd, DRM_IOCTL_GEM_CLOSE, &cl);
        }
        bo = CachedTextureBo{};
    }

    bool ensureTextureBo(CachedTextureBo& bo, uint32_t w, uint32_t h, uint32_t bpp) {
        const uint32_t texStride = alignUp(w * bpp, 16U);
        const uint64_t needed = static_cast<uint64_t>(texStride) * static_cast<uint64_t>(h);
        if (bo.handle != 0 && bo.width == w && bo.height == h &&
            bo.bpp == bpp && bo.tex_stride == texStride && bo.size >= needed) {
            return true;
        }
        destroyTextureBo(bo);

        struct drm_vita_gem_create gem{};
        gem.size = needed;
        gem.align = 4096U;
        gem.flags = 0U; // Try CDRAM first
        bool isDram = false;
        if (xioctl(mDrmFd, DRM_IOCTL_VITA_GEM_CREATE, &gem) < 0) {
            gem.size = needed;
            gem.align = 4096U;
            gem.flags = VITA_GEM_CREATE_DRAM;
            if (xioctl(mDrmFd, DRM_IOCTL_VITA_GEM_CREATE, &gem) < 0) {
                ALOGW("VITA_GEM_CREATE(%ux%u) failed: %s", w, h, strerror(errno));
                return false;
            }
            isDram = true;
        }

        bo.handle = gem.handle;
        bo.size = gem.size;
        bo.mmap_offset = gem.mmap_offset;
        bo.width = w;
        bo.height = h;
        bo.tex_stride = texStride;
        bo.bpp = bpp;
        bo.is_dram = isDram;
        return true;
    }

    static void unmapSrcCache(int& mappedFd, ino_t& mappedIno, size_t& mappedSize,
                              void*& mappedPtr) {
        if (mappedPtr && mappedPtr != MAP_FAILED && mappedSize > 0) {
            munmap(mappedPtr, mappedSize);
        }
        mappedFd = -1;
        mappedIno = 0;
        mappedSize = 0;
        mappedPtr = nullptr;
    }

    static void* mapSrcCached(int fd, size_t size, int& mappedFd, ino_t& mappedIno,
                              size_t& mappedSize, void*& mappedPtr) {
        if (fd < 0 || size == 0) return MAP_FAILED;
        struct stat st{};
        if (fstat(fd, &st) != 0) return MAP_FAILED;
        if (mappedPtr && mappedPtr != MAP_FAILED && mappedFd == fd &&
            mappedIno == st.st_ino && mappedSize == size) {
            return mappedPtr;
        }
        unmapSrcCache(mappedFd, mappedIno, mappedSize, mappedPtr);
        void* p = mmap(nullptr, size, PROT_READ, MAP_SHARED, fd, 0);
        if (p == MAP_FAILED) return MAP_FAILED;
        mappedFd = fd;
        mappedIno = st.st_ino;
        mappedSize = size;
        mappedPtr = p;
        return p;
    }

    bool uploadBufferToBo(buffer_handle_t buf, CachedTextureBo& bo, bool* ioTexValid,
                          uint32_t* outTexFmt, bool damageValid, bool damageEmpty,
                          const hwc_rect_t& damageRect, int& mappedFd,
                          ino_t& mappedIno, size_t& mappedSize, void*& mappedPtr) {
        const auto* hnd = reinterpret_cast<const private_handle_t*>(buf);
        const bool isYuv = isYuv420Format(hnd->format);
        const bool is565 = (hnd->format == HAL_PIXEL_FORMAT_RGB_565);
        const uint32_t bpp = bytesPerPixelForFormat(hnd->format);
        if ((!isYuv && bpp == 0U) || hnd->fd < 0) return false;

        const uint32_t w = static_cast<uint32_t>(hnd->width);
        const uint32_t h = static_cast<uint32_t>(hnd->height);

        if (isYuv || is565) {
            const uint32_t prevHandle = bo.handle;
            if (!ensureTextureBo(bo, w, h, 4U)) return false;
            if (bo.handle != prevHandle) {
                *ioTexValid = false;
            }
            *outTexFmt = VITA_TEX_FMT_ABGR8888;
            if (*ioTexValid && damageValid && damageEmpty) {
                return true;
            }
            void* srcMap = mapSrcCached(hnd->fd, static_cast<size_t>(hnd->size),
                                        mappedFd, mappedIno, mappedSize, mappedPtr);
            if (srcMap == MAP_FAILED) {
                ALOGW("mmap layer fd=%d size=%d failed: %s", hnd->fd, hnd->size, strerror(errno));
                return false;
            }
            if (!bo.map) {
                void* m = mmap(nullptr, static_cast<size_t>(bo.size), PROT_READ | PROT_WRITE,
                               MAP_SHARED, mDrmFd, static_cast<off_t>(bo.mmap_offset));
                if (m != MAP_FAILED) {
                    bo.map = m;
                }
            }
            if (!bo.map || bo.map == MAP_FAILED) {
                return false;
            }
            const uint8_t* srcBytes = static_cast<const uint8_t*>(srcMap);
            uint8_t* dstBytes = static_cast<uint8_t*>(bo.map);
            int ok = 0;
            if (isYuv) {
                ok = vita_conv_yv12_to_abgr8888(srcBytes, static_cast<size_t>(hnd->size),
                                                 w, h, static_cast<uint32_t>(hnd->stride),
                                                 dstBytes, bo.tex_stride);
            } else {
                ok = vita_conv_rgb565_to_abgr8888(srcBytes, static_cast<size_t>(hnd->size),
                                                   w, h, static_cast<uint32_t>(hnd->stride) * 2U,
                                                   dstBytes, bo.tex_stride);
            }
            if (!ok) {
                return false;
            }
            *ioTexValid = true;
            return true;
        }

        const uint32_t srcStride = static_cast<uint32_t>(hnd->stride) * bpp;
        const uint32_t prevHandle = bo.handle;
        if (!ensureTextureBo(bo, w, h, bpp)) return false;
        if (bo.handle != prevHandle) {
            *ioTexValid = false;
        }

        if (hnd->format == HAL_PIXEL_FORMAT_RGB_565) {
            *outTexFmt = VITA_PTLA_FMT_RGB565;
        } else if (hnd->format == HAL_PIXEL_FORMAT_BGRA_8888) {
            *outTexFmt = VITA_PTLA_FMT_ARGB8888;
        } else {
            *outTexFmt = VITA_TEX_FMT_ABGR8888;
        }

        if (*ioTexValid && damageValid && damageEmpty) {
            return true;
        }

        uint32_t ux = 0U;
        uint32_t uy = 0U;
        uint32_t uw = w;
        uint32_t uh = h;
        if (*ioTexValid && damageValid) {
            const int32_t iw = static_cast<int32_t>(w);
            const int32_t ih = static_cast<int32_t>(h);
            const int32_t cx0 = std::max<int32_t>(0, std::min<int32_t>(damageRect.left, iw));
            const int32_t cy0 = std::max<int32_t>(0, std::min<int32_t>(damageRect.top, ih));
            const int32_t cx1 = std::max<int32_t>(0, std::min<int32_t>(damageRect.right, iw));
            const int32_t cy1 = std::max<int32_t>(0, std::min<int32_t>(damageRect.bottom, ih));
            if (cx1 <= cx0 || cy1 <= cy0) {
                return true;
            }
            ux = static_cast<uint32_t>(cx0);
            uy = static_cast<uint32_t>(cy0);
            uw = static_cast<uint32_t>(cx1 - cx0);
            uh = static_cast<uint32_t>(cy1 - cy0);
        }

        void* srcMap = mapSrcCached(hnd->fd, static_cast<size_t>(hnd->size),
                                    mappedFd, mappedIno, mappedSize, mappedPtr);
        if (srcMap == MAP_FAILED) {
            ALOGW("mmap layer fd=%d size=%d failed: %s", hnd->fd, hnd->size, strerror(errno));
            return false;
        }

        const uint32_t uploadFmt = (bpp == 2U) ? VITA_PTLA_FMT_RGB565 : VITA_PTLA_FMT_ARGB8888;
        bool uploaded = false;
        if (!bo.is_dram) {
            const uint8_t* srcRect = static_cast<const uint8_t*>(srcMap) +
                                     static_cast<size_t>(uy) * srcStride +
                                     static_cast<size_t>(ux) * bpp;
            struct drm_vita_ptla_upload up{};
            up.src_ptr = reinterpret_cast<uint64_t>(srcRect);
            up.dst_handle = bo.handle;
            up.dst_offset = 0;
            up.src_stride = srcStride;
            up.dst_stride = bo.tex_stride;
            up.fmt = uploadFmt;
            up.dx = ux;
            up.dy = uy;
            up.width = uw;
            up.height = uh;
            if (xioctl(mDrmFd, DRM_IOCTL_VITA_PTLA_UPLOAD, &up) == 0) {
                uploaded = true;
            }
        }

        if (!uploaded) {
            if (!bo.map) {
                void* m = mmap(nullptr, static_cast<size_t>(bo.size), PROT_READ | PROT_WRITE,
                               MAP_SHARED, mDrmFd, static_cast<off_t>(bo.mmap_offset));
                if (m != MAP_FAILED) {
                    bo.map = m;
                }
            }
            if (bo.map && bo.map != MAP_FAILED) {
                const uint8_t* srcBytes = static_cast<const uint8_t*>(srcMap);
                uint8_t* dstBytes = static_cast<uint8_t*>(bo.map);
                const uint32_t rowBytes = uw * bpp;
                const size_t colOff = static_cast<size_t>(ux) * bpp;
                for (uint32_t y = uy; y < uy + uh; ++y) {
                    memcpy(dstBytes + static_cast<size_t>(y) * bo.tex_stride + colOff,
                           srcBytes + static_cast<size_t>(y) * srcStride + colOff, rowBytes);
                }
                uploaded = true;
            }
        }

        if (!uploaded) return false;

        *ioTexValid = true;
        return true;
    }

    void vsyncThreadLoop() {
        while (true) {
            HWC2_PFN_VSYNC cb = nullptr;
            hwc2_callback_data_t cbData = nullptr;
            {
                std::unique_lock<std::mutex> lk(mVsyncMutex);
                mVsyncCv.wait(lk, [this] {
                    return !mVsyncThreadRunning || mVsyncEnabled;
                });
                if (!mVsyncThreadRunning) break;
                cb = mVsyncCallback;
                cbData = mVsyncData;
            }

            union drm_wait_vblank vbl{};
            vbl.request.type = _DRM_VBLANK_RELATIVE;
            vbl.request.sequence = 1;
            if (xioctl(mDrmFd, DRM_IOCTL_WAIT_VBLANK, &vbl) < 0) {
                struct timespec ts{0, 16666667L};
                nanosleep(&ts, nullptr);
            }

            struct timespec now{};
            clock_gettime(CLOCK_MONOTONIC, &now);
            const int64_t timestamp = static_cast<int64_t>(now.tv_sec) * 1000000000LL +
                                      static_cast<int64_t>(now.tv_nsec);
            if (cb) {
                cb(cbData, kPrimaryDisplayId, timestamp);
            }
        }
    }
};

static VitaHwcDevice* toDev(hwc2_device_t* device) {
    return reinterpret_cast<VitaHwcDevice*>(device);
}

// HWC2 Function Hooks
static int32_t hook_acceptDisplayChanges(hwc2_device_t* d, hwc2_display_t disp) {
    return toDev(d)->acceptDisplayChanges(disp);
}

static int32_t hook_createLayer(hwc2_device_t* d, hwc2_display_t disp, hwc2_layer_t* outLayer) {
    return toDev(d)->createLayer(disp, outLayer);
}

static int32_t hook_createVirtualDisplay(hwc2_device_t*, uint32_t, uint32_t, int32_t*,
                                         hwc2_display_t*) {
    return HWC2_ERROR_UNSUPPORTED;
}

static int32_t hook_destroyLayer(hwc2_device_t* d, hwc2_display_t disp, hwc2_layer_t layer) {
    return toDev(d)->destroyLayer(disp, layer);
}

static int32_t hook_destroyVirtualDisplay(hwc2_device_t*, hwc2_display_t) {
    return HWC2_ERROR_BAD_DISPLAY;
}

static void hook_dump(hwc2_device_t* d, uint32_t* outSize, char* outBuffer) {
    static constexpr char kDump[] = "hwcomposer.vita (SGX543MP4+ KMS HWC2)\n";
    uint32_t len = sizeof(kDump) - 1U;
    if (!outBuffer) {
        *outSize = len;
    } else {
        uint32_t n = std::min(*outSize, len);
        memcpy(outBuffer, kDump, n);
        *outSize = n;
    }
    (void)d;
}

static int32_t hook_getActiveConfig(hwc2_device_t*, hwc2_display_t disp, hwc2_config_t* outConfig) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    *outConfig = kDefaultConfigId;
    return HWC2_ERROR_NONE;
}

static int32_t hook_getChangedCompositionTypes(hwc2_device_t* d, hwc2_display_t disp,
                                               uint32_t* outNumElements,
                                               hwc2_layer_t* outLayers, int32_t* outTypes) {
    return toDev(d)->getChangedCompositionTypes(disp, outNumElements, outLayers, outTypes);
}

static int32_t hook_getClientTargetSupport(hwc2_device_t* d, hwc2_display_t disp,
                                           uint32_t w, uint32_t h, int32_t fmt, int32_t ds) {
    return toDev(d)->getClientTargetSupport(disp, w, h, fmt, ds);
}

static int32_t hook_getColorModes(hwc2_device_t*, hwc2_display_t disp, uint32_t* outNumModes,
                                  int32_t* outModes) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    if (!outModes) {
        *outNumModes = 1;
    } else if (*outNumModes >= 1) {
        outModes[0] = HAL_COLOR_MODE_NATIVE;
        *outNumModes = 1;
    }
    return HWC2_ERROR_NONE;
}

static int32_t hook_getDisplayAttribute(hwc2_device_t* d, hwc2_display_t disp, hwc2_config_t cfg,
                                        int32_t attr, int32_t* outValue) {
    return toDev(d)->getDisplayAttribute(disp, cfg, attr, outValue);
}

static int32_t hook_getDisplayConfigs(hwc2_device_t* d, hwc2_display_t disp,
                                      uint32_t* outNumConfigs, hwc2_config_t* outConfigs) {
    return toDev(d)->getDisplayConfigs(disp, outNumConfigs, outConfigs);
}

static int32_t hook_getDisplayName(hwc2_device_t* d, hwc2_display_t disp,
                                   uint32_t* outSize, char* outName) {
    return toDev(d)->getDisplayName(disp, outSize, outName);
}

static int32_t hook_getDisplayRequests(hwc2_device_t*, hwc2_display_t disp,
                                       int32_t* outDisplayRequests, uint32_t* outNumElements,
                                       hwc2_layer_t*, int32_t*) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    *outDisplayRequests = 0;
    *outNumElements = 0;
    return HWC2_ERROR_NONE;
}

static int32_t hook_getDisplayType(hwc2_device_t* d, hwc2_display_t disp, int32_t* outType) {
    return toDev(d)->getDisplayType(disp, outType);
}

static int32_t hook_getDozeSupport(hwc2_device_t*, hwc2_display_t disp, int32_t* outSupport) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    *outSupport = 0;
    return HWC2_ERROR_NONE;
}

static int32_t hook_getHdrCapabilities(hwc2_device_t*, hwc2_display_t disp,
                                       uint32_t* outNumTypes, int32_t*, float* outMaxLum,
                                       float* outMaxAvgLum, float* outMinLum) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    *outNumTypes = 0;
    *outMaxLum = 0.0f;
    *outMaxAvgLum = 0.0f;
    *outMinLum = 0.0f;
    return HWC2_ERROR_NONE;
}

static uint32_t hook_getMaxVirtualDisplayCount(hwc2_device_t*) {
    return 0;
}

static int32_t hook_getReleaseFences(hwc2_device_t* d, hwc2_display_t disp,
                                     uint32_t* outNumElements,
                                     hwc2_layer_t* outLayers, int32_t* outFences) {
    return toDev(d)->getReleaseFences(disp, outNumElements, outLayers, outFences);
}

static int32_t hook_presentDisplay(hwc2_device_t* d, hwc2_display_t disp, int32_t* outPresentFence) {
    return toDev(d)->presentDisplay(disp, outPresentFence);
}

static int32_t hook_registerCallback(hwc2_device_t* d, int32_t descriptor,
                                     hwc2_callback_data_t data,
                                     hwc2_function_pointer_t pointer) {
    return toDev(d)->registerCallback(descriptor, data, pointer);
}

static int32_t hook_setActiveConfig(hwc2_device_t*, hwc2_display_t disp, hwc2_config_t cfg) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    return (cfg == kDefaultConfigId) ? HWC2_ERROR_NONE : HWC2_ERROR_BAD_CONFIG;
}

static int32_t hook_setClientTarget(hwc2_device_t* d, hwc2_display_t disp, buffer_handle_t target,
                                    int32_t acquireFence, int32_t dataspace, hwc_region_t damage) {
    return toDev(d)->setClientTarget(disp, target, acquireFence, dataspace, damage);
}

static int32_t hook_setColorMode(hwc2_device_t*, hwc2_display_t disp, int32_t mode) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    return (mode == HAL_COLOR_MODE_NATIVE) ? HWC2_ERROR_NONE : HWC2_ERROR_BAD_PARAMETER;
}

static int32_t hook_setColorTransform(hwc2_device_t*, hwc2_display_t disp, const float*,
                                      int32_t hint) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    return (hint == HAL_COLOR_TRANSFORM_IDENTITY) ? HWC2_ERROR_NONE : HWC2_ERROR_UNSUPPORTED;
}

static int32_t hook_setCursorPosition(hwc2_device_t*, hwc2_display_t disp, hwc2_layer_t,
                                      int32_t, int32_t) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setLayerBuffer(hwc2_device_t* d, hwc2_display_t disp, hwc2_layer_t layerId,
                                   buffer_handle_t buffer, int32_t acquireFence) {
    return toDev(d)->setLayerBuffer(disp, layerId, buffer, acquireFence);
}

static int32_t hook_setLayerSurfaceDamage(hwc2_device_t* d, hwc2_display_t disp,
                                          hwc2_layer_t layerId, hwc_region_t damage) {
    return toDev(d)->setLayerSurfaceDamage(disp, layerId, damage);
}

static int32_t hook_setLayerBlendMode(hwc2_device_t* d, hwc2_display_t disp,
                                      hwc2_layer_t layerId, int32_t mode) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    VitaLayer* l = toDev(d)->findLayerLocked(layerId);
    if (!l) return HWC2_ERROR_BAD_LAYER;
    l->blendMode = mode;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setLayerColor(hwc2_device_t* d, hwc2_display_t disp, hwc2_layer_t layerId,
                                  hwc_color_t color) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    VitaLayer* l = toDev(d)->findLayerLocked(layerId);
    if (!l) return HWC2_ERROR_BAD_LAYER;
    l->color = color;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setLayerCompositionType(hwc2_device_t* d, hwc2_display_t disp,
                                            hwc2_layer_t layerId, int32_t type) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    VitaLayer* l = toDev(d)->findLayerLocked(layerId);
    if (!l) return HWC2_ERROR_BAD_LAYER;
    l->compositionType = type;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setLayerDataspace(hwc2_device_t*, hwc2_display_t disp, hwc2_layer_t,
                                      int32_t) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setLayerDisplayFrame(hwc2_device_t* d, hwc2_display_t disp,
                                         hwc2_layer_t layerId, hwc_rect_t frame) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    VitaLayer* l = toDev(d)->findLayerLocked(layerId);
    if (!l) return HWC2_ERROR_BAD_LAYER;
    l->displayFrame = frame;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setLayerPlaneAlpha(hwc2_device_t* d, hwc2_display_t disp,
                                       hwc2_layer_t layerId, float alpha) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    VitaLayer* l = toDev(d)->findLayerLocked(layerId);
    if (!l) return HWC2_ERROR_BAD_LAYER;
    l->planeAlpha = alpha;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setLayerSidebandStream(hwc2_device_t*, hwc2_display_t disp, hwc2_layer_t,
                                           const native_handle_t*) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    return HWC2_ERROR_UNSUPPORTED;
}

static int32_t hook_setLayerSourceCrop(hwc2_device_t* d, hwc2_display_t disp,
                                       hwc2_layer_t layerId, hwc_frect_t crop) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    VitaLayer* l = toDev(d)->findLayerLocked(layerId);
    if (!l) return HWC2_ERROR_BAD_LAYER;
    l->sourceCrop = crop;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setLayerTransform(hwc2_device_t* d, hwc2_display_t disp,
                                      hwc2_layer_t layerId, int32_t transform) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    VitaLayer* l = toDev(d)->findLayerLocked(layerId);
    if (!l) return HWC2_ERROR_BAD_LAYER;
    l->transform = transform;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setLayerVisibleRegion(hwc2_device_t*, hwc2_display_t disp, hwc2_layer_t,
                                          hwc_region_t) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setLayerZOrder(hwc2_device_t* d, hwc2_display_t disp,
                                   hwc2_layer_t layerId, uint32_t z) {
    if (disp != kPrimaryDisplayId) return HWC2_ERROR_BAD_DISPLAY;
    VitaLayer* l = toDev(d)->findLayerLocked(layerId);
    if (!l) return HWC2_ERROR_BAD_LAYER;
    l->zOrder = z;
    return HWC2_ERROR_NONE;
}

static int32_t hook_setOutputBuffer(hwc2_device_t*, hwc2_display_t, buffer_handle_t, int32_t) {
    return HWC2_ERROR_BAD_DISPLAY;
}

static int32_t hook_setPowerMode(hwc2_device_t* d, hwc2_display_t disp, int32_t mode) {
    return toDev(d)->setPowerMode(disp, mode);
}

static int32_t hook_setVsyncEnabled(hwc2_device_t* d, hwc2_display_t disp, int32_t enabled) {
    return toDev(d)->setVsyncEnabled(disp, enabled);
}

static int32_t hook_validateDisplay(hwc2_device_t* d, hwc2_display_t disp,
                                    uint32_t* outNumTypes, uint32_t* outNumRequests) {
    return toDev(d)->validateDisplay(disp, outNumTypes, outNumRequests);
}

static void hwc_getCapabilities(hwc2_device_t*, uint32_t* outCount, int32_t*) {
    *outCount = 0;
}

static hwc2_function_pointer_t hwc_getFunction(hwc2_device_t*, int32_t descriptor) {
    switch (descriptor) {
        case HWC2_FUNCTION_ACCEPT_DISPLAY_CHANGES:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_acceptDisplayChanges);
        case HWC2_FUNCTION_CREATE_LAYER:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_createLayer);
        case HWC2_FUNCTION_CREATE_VIRTUAL_DISPLAY:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_createVirtualDisplay);
        case HWC2_FUNCTION_DESTROY_LAYER:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_destroyLayer);
        case HWC2_FUNCTION_DESTROY_VIRTUAL_DISPLAY:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_destroyVirtualDisplay);
        case HWC2_FUNCTION_DUMP:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_dump);
        case HWC2_FUNCTION_GET_ACTIVE_CONFIG:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getActiveConfig);
        case HWC2_FUNCTION_GET_CHANGED_COMPOSITION_TYPES:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getChangedCompositionTypes);
        case HWC2_FUNCTION_GET_CLIENT_TARGET_SUPPORT:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getClientTargetSupport);
        case HWC2_FUNCTION_GET_COLOR_MODES:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getColorModes);
        case HWC2_FUNCTION_GET_DISPLAY_ATTRIBUTE:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getDisplayAttribute);
        case HWC2_FUNCTION_GET_DISPLAY_CONFIGS:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getDisplayConfigs);
        case HWC2_FUNCTION_GET_DISPLAY_NAME:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getDisplayName);
        case HWC2_FUNCTION_GET_DISPLAY_REQUESTS:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getDisplayRequests);
        case HWC2_FUNCTION_GET_DISPLAY_TYPE:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getDisplayType);
        case HWC2_FUNCTION_GET_DOZE_SUPPORT:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getDozeSupport);
        case HWC2_FUNCTION_GET_HDR_CAPABILITIES:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getHdrCapabilities);
        case HWC2_FUNCTION_GET_MAX_VIRTUAL_DISPLAY_COUNT:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getMaxVirtualDisplayCount);
        case HWC2_FUNCTION_GET_RELEASE_FENCES:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_getReleaseFences);
        case HWC2_FUNCTION_PRESENT_DISPLAY:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_presentDisplay);
        case HWC2_FUNCTION_REGISTER_CALLBACK:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_registerCallback);
        case HWC2_FUNCTION_SET_ACTIVE_CONFIG:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setActiveConfig);
        case HWC2_FUNCTION_SET_CLIENT_TARGET:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setClientTarget);
        case HWC2_FUNCTION_SET_COLOR_MODE:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setColorMode);
        case HWC2_FUNCTION_SET_COLOR_TRANSFORM:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setColorTransform);
        case HWC2_FUNCTION_SET_CURSOR_POSITION:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setCursorPosition);
        case HWC2_FUNCTION_SET_LAYER_BUFFER:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerBuffer);
        case HWC2_FUNCTION_SET_LAYER_SURFACE_DAMAGE:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerSurfaceDamage);
        case HWC2_FUNCTION_SET_LAYER_BLEND_MODE:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerBlendMode);
        case HWC2_FUNCTION_SET_LAYER_COLOR:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerColor);
        case HWC2_FUNCTION_SET_LAYER_COMPOSITION_TYPE:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerCompositionType);
        case HWC2_FUNCTION_SET_LAYER_DATASPACE:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerDataspace);
        case HWC2_FUNCTION_SET_LAYER_DISPLAY_FRAME:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerDisplayFrame);
        case HWC2_FUNCTION_SET_LAYER_PLANE_ALPHA:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerPlaneAlpha);
        case HWC2_FUNCTION_SET_LAYER_SIDEBAND_STREAM:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerSidebandStream);
        case HWC2_FUNCTION_SET_LAYER_SOURCE_CROP:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerSourceCrop);
        case HWC2_FUNCTION_SET_LAYER_TRANSFORM:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerTransform);
        case HWC2_FUNCTION_SET_LAYER_VISIBLE_REGION:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerVisibleRegion);
        case HWC2_FUNCTION_SET_LAYER_Z_ORDER:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setLayerZOrder);
        case HWC2_FUNCTION_SET_OUTPUT_BUFFER:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setOutputBuffer);
        case HWC2_FUNCTION_SET_POWER_MODE:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setPowerMode);
        case HWC2_FUNCTION_SET_VSYNC_ENABLED:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_setVsyncEnabled);
        case HWC2_FUNCTION_VALIDATE_DISPLAY:
            return reinterpret_cast<hwc2_function_pointer_t>(hook_validateDisplay);
        default:
            return nullptr;
    }
}

static int hwc_close(hw_device_t* dev) {
    delete reinterpret_cast<VitaHwcDevice*>(dev);
    return 0;
}

static int hwc_open(const struct hw_module_t* module, const char* id,
                    struct hw_device_t** device) {
    if (strcmp(id, HWC_HARDWARE_COMPOSER) != 0) {
        return -EINVAL;
    }

    auto* dev = new VitaHwcDevice();
    if (!dev->init()) {
        delete dev;
        return -ENODEV;
    }

    dev->base.common.tag = HARDWARE_DEVICE_TAG;
    dev->base.common.version = HWC_DEVICE_API_VERSION_2_0;
    dev->base.common.module = const_cast<hw_module_t*>(module);
    dev->base.common.close = hwc_close;
    dev->base.getCapabilities = hwc_getCapabilities;
    dev->base.getFunction = hwc_getFunction;

    *device = &dev->base.common;
    return 0;
}

static struct hw_module_methods_t hwc_module_methods = {
    .open = hwc_open,
};

}  // namespace

hw_module_t HAL_MODULE_INFO_SYM = {
    .tag = HARDWARE_MODULE_TAG,
    .module_api_version = HWC_MODULE_API_VERSION_0_1,
    .hal_api_version = HARDWARE_HAL_API_VERSION,
    .id = HWC_HARDWARE_MODULE_ID,
    .name = "PlayStation Vita SGX543MP4+ HWC2",
    .author = "AndroidOnVita",
    .methods = &hwc_module_methods,
};
