#define LOG_TAG "VitaVeneziaAVCDec"
#include <utils/Log.h>

#include "VitaVeneziaAVCDec.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <hardware/gralloc.h>
#include <hardware/hardware.h>
#include <media/hardware/HardwareAPI.h>
#include <media/stagefright/MediaDefs.h>
#include <system/graphics.h>

namespace android {

namespace {

static const char *kComponentRole = "video_decoder.avc";
static const char *kVideoDevPath = "/dev/video0";

static const CodecProfileLevel kProfileLevels[] = {
    { OMX_VIDEO_AVCProfileConstrainedBaseline, OMX_VIDEO_AVCLevel42 },
    { OMX_VIDEO_AVCProfileBaseline, OMX_VIDEO_AVCLevel42 },
    { OMX_VIDEO_AVCProfileMain, OMX_VIDEO_AVCLevel42 },
    { OMX_VIDEO_AVCProfileConstrainedHigh, OMX_VIDEO_AVCLevel42 },
    { OMX_VIDEO_AVCProfileHigh, OMX_VIDEO_AVCLevel42 },
};

static int xioctl(int fd, unsigned long req, void *arg) {
    int r;
    do {
        r = ioctl(fd, req, arg);
    } while (r == -1 && errno == EINTR);
    return r;
}

}  // namespace

VitaVeneziaAVCDec::VitaVeneziaAVCDec(
        const char *name,
        const OMX_CALLBACKTYPE *callbacks,
        OMX_PTR appData,
        OMX_COMPONENTTYPE **component)
    : SoftVideoDecoderOMXComponent(
            name, kComponentRole, OMX_VIDEO_CodingAVC,
            kProfileLevels, ARRAY_SIZE(kProfileLevels),
            320 /* width */, 240 /* height */, callbacks,
            appData, component),
      mFd(-1),
      mV4l2Started(false),
      mV4l2Failed(false),
      mReceivedEOS(false),
      mV4l2EosReached(false),
      mSentEOS(false),
      mSawVclSinceCsd(false),
      mNeedCsdResend(false),
      mNativeBuffersEnabled(false),
      mCapWidth(320),
      mCapHeight(240),
      mCapSizeImage((320 * 240 * 3) / 2),
      mInFlightFrames(0),
      mGralloc(nullptr) {
    initPorts(1 /* numMinInputBuffers */, kNumInputBuffers, kInputBufSize,
              1 /* numMinOutputBuffers */, kNumOutputBuffers, MEDIA_MIMETYPE_VIDEO_AVC);
}

VitaVeneziaAVCDec::~VitaVeneziaAVCDec() {
    teardownV4L2();
}

OMX_ERRORTYPE VitaVeneziaAVCDec::getExtensionIndex(
        const char *name, OMX_INDEXTYPE *index) {
    if (name == nullptr || index == nullptr) {
        return OMX_ErrorBadParameter;
    }
    if (!strcmp(name, "OMX.google.android.index.enableAndroidNativeBuffers")) {
        *index = static_cast<OMX_INDEXTYPE>(kEnableAndroidNativeBuffersIndex);
        return OMX_ErrorNone;
    }
    if (!strcmp(name, "OMX.google.android.index.getAndroidNativeBufferUsage")) {
        *index = static_cast<OMX_INDEXTYPE>(kGetAndroidNativeBufferUsageIndex);
        return OMX_ErrorNone;
    }
    if (!strcmp(name, "OMX.google.android.index.useAndroidNativeBuffer2")) {
        *index = static_cast<OMX_INDEXTYPE>(kUseAndroidNativeBuffer2Index);
        return OMX_ErrorNone;
    }
    return SoftVideoDecoderOMXComponent::getExtensionIndex(name, index);
}

OMX_ERRORTYPE VitaVeneziaAVCDec::internalGetParameter(
        OMX_INDEXTYPE index, OMX_PTR params) {
    const int32_t indexFull = index;
    switch (indexFull) {
        case kGetAndroidNativeBufferUsageIndex:
        {
            GetAndroidNativeBufferUsageParams *usageParams =
                    static_cast<GetAndroidNativeBufferUsageParams *>(params);
            if (!isValidOMXParam(usageParams)) {
                return OMX_ErrorBadParameter;
            }
            if (usageParams->nPortIndex != kOutputPortIndex) {
                return OMX_ErrorBadPortIndex;
            }
            usageParams->nUsage = GRALLOC_USAGE_SW_WRITE_OFTEN | GRALLOC_USAGE_SW_READ_OFTEN;
            return OMX_ErrorNone;
        }
        case OMX_IndexParamVideoPortFormat:
        {
            OMX_VIDEO_PARAM_PORTFORMATTYPE *formatParams =
                    static_cast<OMX_VIDEO_PARAM_PORTFORMATTYPE *>(params);
            if (!isValidOMXParam(formatParams)) {
                return OMX_ErrorBadParameter;
            }
            if (mNativeBuffersEnabled && formatParams->nPortIndex == kOutputPortIndex) {
                if (formatParams->nIndex > 0) {
                    return OMX_ErrorNoMore;
                }
                formatParams->eCompressionFormat = OMX_VIDEO_CodingUnused;
                formatParams->eColorFormat =
                        static_cast<OMX_COLOR_FORMATTYPE>(HAL_PIXEL_FORMAT_YV12);
                formatParams->xFramerate = 0;
                return OMX_ErrorNone;
            }
            break;
        }
        default:
            break;
    }
    return SoftVideoDecoderOMXComponent::internalGetParameter(index, params);
}

OMX_ERRORTYPE VitaVeneziaAVCDec::internalSetParameter(
        OMX_INDEXTYPE index, const OMX_PTR params) {
    const int32_t indexFull = index;
    switch (indexFull) {
        case kEnableAndroidNativeBuffersIndex:
        {
            const EnableAndroidNativeBuffersParams *nbParams =
                    static_cast<const EnableAndroidNativeBuffersParams *>(params);
            if (!isValidOMXParam(nbParams)) {
                return OMX_ErrorBadParameter;
            }
            if (nbParams->nPortIndex != kOutputPortIndex) {
                return OMX_ErrorBadPortIndex;
            }
            mNativeBuffersEnabled = (nbParams->enable != OMX_FALSE);
            OMX_PARAM_PORTDEFINITIONTYPE *outDef =
                    &editPortInfo(kOutputPortIndex)->mDef;
            outDef->format.video.eColorFormat = mNativeBuffersEnabled
                    ? static_cast<OMX_COLOR_FORMATTYPE>(HAL_PIXEL_FORMAT_YV12)
                    : OMX_COLOR_FormatYUV420Planar;
            ALOGI("AndroidNativeBuffers %s on output port (fmt=0x%x)",
                  mNativeBuffersEnabled ? "enabled" : "disabled",
                  outDef->format.video.eColorFormat);
            return OMX_ErrorNone;
        }
        case OMX_IndexParamVideoPortFormat:
        {
            const OMX_VIDEO_PARAM_PORTFORMATTYPE *formatParams =
                    static_cast<const OMX_VIDEO_PARAM_PORTFORMATTYPE *>(params);
            if (!isValidOMXParam(formatParams)) {
                return OMX_ErrorBadParameter;
            }
            if (mNativeBuffersEnabled && formatParams->nPortIndex == kOutputPortIndex) {
                if (formatParams->eCompressionFormat == OMX_VIDEO_CodingUnused &&
                    (formatParams->eColorFormat ==
                            static_cast<OMX_COLOR_FORMATTYPE>(HAL_PIXEL_FORMAT_YV12) ||
                     formatParams->eColorFormat == OMX_COLOR_FormatYUV420Planar)) {
                    return OMX_ErrorNone;
                }
                return OMX_ErrorUnsupportedSetting;
            }
            break;
        }
        case OMX_IndexParamPortDefinition:
        {
            const OMX_PARAM_PORTDEFINITIONTYPE *newParams =
                    static_cast<const OMX_PARAM_PORTDEFINITIONTYPE *>(params);
            if (!isValidOMXParam(newParams)) {
                return OMX_ErrorBadParameter;
            }
            OMX_ERRORTYPE err = SoftVideoDecoderOMXComponent::internalSetParameter(index, params);
            if (err == OMX_ErrorNone && mNativeBuffersEnabled &&
                newParams->nPortIndex == kOutputPortIndex) {
                editPortInfo(kOutputPortIndex)->mDef.format.video.eColorFormat =
                        static_cast<OMX_COLOR_FORMATTYPE>(HAL_PIXEL_FORMAT_YV12);
            }
            return err;
        }
        default:
            break;
    }
    return SoftVideoDecoderOMXComponent::internalSetParameter(index, params);
}

void VitaVeneziaAVCDec::updatePortDefinitions(bool updateCrop, bool updateInputSize) {
    SoftVideoDecoderOMXComponent::updatePortDefinitions(updateCrop, updateInputSize);
    if (mNativeBuffersEnabled) {
        editPortInfo(kOutputPortIndex)->mDef.format.video.eColorFormat =
                static_cast<OMX_COLOR_FORMATTYPE>(HAL_PIXEL_FORMAT_YV12);
    }
}

bool VitaVeneziaAVCDec::writeFrameToGraphicBuffer(
        buffer_handle_t handle,
        const uint8_t *srcY,
        const uint8_t *srcU,
        const uint8_t *srcV) {
    if (handle == nullptr) {
        return false;
    }
    if (mGralloc == nullptr) {
        const hw_module_t *mod = nullptr;
        if (hw_get_module(GRALLOC_HARDWARE_MODULE_ID, &mod) != 0 || mod == nullptr) {
            ALOGE("Failed to open gralloc module");
            return false;
        }
        mGralloc = reinterpret_cast<const gralloc_module_t *>(mod);
    }

    uint32_t copyW = (mCropWidth > 0 && mCropWidth <= mCapWidth) ? mCropWidth : mCapWidth;
    uint32_t copyH = (mCropHeight > 0 && mCropHeight <= mCapHeight) ? mCropHeight : mCapHeight;

    struct android_ycbcr ycbcr;
    memset(&ycbcr, 0, sizeof(ycbcr));
    if (mGralloc->lock_ycbcr == nullptr) {
        ALOGE("gralloc module missing lock_ycbcr");
        return false;
    }
    int err = mGralloc->lock_ycbcr(
            mGralloc, handle, GRALLOC_USAGE_SW_WRITE_OFTEN, 0, 0,
            static_cast<int>(copyW), static_cast<int>(copyH), &ycbcr);
    if (err != 0 || ycbcr.y == nullptr || ycbcr.cb == nullptr || ycbcr.cr == nullptr) {
        ALOGE("gralloc lock_ycbcr failed: %d", err);
        return false;
    }

    uint8_t *dstY = static_cast<uint8_t *>(ycbcr.y);
    uint8_t *dstU = static_cast<uint8_t *>(ycbcr.cb);
    uint8_t *dstV = static_cast<uint8_t *>(ycbcr.cr);
    size_t srcYStride = mCapWidth;
    size_t srcUVStride = mCapWidth / 2;
    size_t halfW = copyW / 2;
    size_t halfH = copyH / 2;

    for (size_t r = 0; r < copyH; ++r) {
        memcpy(dstY + r * ycbcr.ystride, srcY + r * srcYStride, copyW);
    }
    if (ycbcr.chroma_step == 1) {
        for (size_t r = 0; r < halfH; ++r) {
            memcpy(dstU + r * ycbcr.cstride, srcU + r * srcUVStride, halfW);
            memcpy(dstV + r * ycbcr.cstride, srcV + r * srcUVStride, halfW);
        }
    } else {
        size_t step = ycbcr.chroma_step;
        for (size_t r = 0; r < halfH; ++r) {
            const uint8_t *su = srcU + r * srcUVStride;
            const uint8_t *sv = srcV + r * srcUVStride;
            uint8_t *du = dstU + r * ycbcr.cstride;
            uint8_t *dv = dstV + r * ycbcr.cstride;
            for (size_t c = 0; c < halfW; ++c) {
                du[c * step] = su[c];
                dv[c * step] = sv[c];
            }
        }
    }

    mGralloc->unlock(mGralloc, handle);
    return true;
}

bool VitaVeneziaAVCDec::isFatalFdError(int err) {
    return err != EAGAIN && err != EWOULDBLOCK && err != EINTR;
}

bool VitaVeneziaAVCDec::containsVclNal(const uint8_t *data, size_t len) {
    size_t i = 0;
    while (i + 4 < len) {
        if (data[i] == 0x00 && data[i + 1] == 0x00) {
            size_t startLen = 0;
            if (data[i + 2] == 0x01) {
                startLen = 3;
            } else if (i + 4 < len && data[i + 2] == 0x00 && data[i + 3] == 0x01) {
                startLen = 4;
            }
            if (startLen > 0) {
                uint8_t nalType = data[i + startLen] & 0x1F;
                if (nalType >= 1 && nalType <= 5) {
                    return true;
                }
                i += startLen + 1;
                continue;
            }
        }
        ++i;
    }
    return false;
}

bool VitaVeneziaAVCDec::allocAndQueueCapture() {
    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof(req));
    req.count = kNumOutputBuffers;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (xioctl(mFd, VIDIOC_REQBUFS, &req) < 0 || req.count == 0) {
        ALOGE("VIDIOC_REQBUFS(CAPTURE) failed: %s", strerror(errno));
        return false;
    }

    uint32_t count = req.count > kNumOutputBuffers ? kNumOutputBuffers : req.count;
    for (uint32_t i = 0; i < count; ++i) {
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (xioctl(mFd, VIDIOC_QUERYBUF, &buf) < 0) {
            ALOGE("VIDIOC_QUERYBUF(CAPTURE %u) failed: %s", i, strerror(errno));
            return false;
        }
        void *addr = mmap(nullptr, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED,
                          mFd, buf.m.offset);
        if (addr == MAP_FAILED) {
            ALOGE("mmap(CAPTURE %u) failed: %s", i, strerror(errno));
            return false;
        }
        mCapBufs[i].addr = addr;
        mCapBufs[i].length = buf.length;
        mCapBufs[i].queued = false;

        if (xioctl(mFd, VIDIOC_QBUF, &buf) < 0) {
            ALOGE("VIDIOC_QBUF(CAPTURE %u) failed: %s", i, strerror(errno));
            return false;
        }
        mCapBufs[i].queued = true;
    }
    return true;
}

void VitaVeneziaAVCDec::releaseCaptureBuffers() {
    for (uint32_t i = 0; i < kNumOutputBuffers; ++i) {
        if (mCapBufs[i].addr != nullptr) {
            munmap(mCapBufs[i].addr, mCapBufs[i].length);
            mCapBufs[i].addr = nullptr;
            mCapBufs[i].length = 0;
        }
        mCapBufs[i].queued = false;
    }
    if (mFd >= 0) {
        struct v4l2_requestbuffers req;
        memset(&req, 0, sizeof(req));
        req.count = 0;
        req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        req.memory = V4L2_MEMORY_MMAP;
        xioctl(mFd, VIDIOC_REQBUFS, &req);
    }
}

bool VitaVeneziaAVCDec::ensureV4L2Started() {
    if (mV4l2Started) {
        return true;
    }
    if (mV4l2Failed) {
        return false;
    }

    mFd = open(kVideoDevPath, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (mFd < 0) {
        ALOGE("Failed to open %s: %s", kVideoDevPath, strerror(errno));
        mV4l2Failed = true;
        return false;
    }

    struct v4l2_event_subscription sub;
    memset(&sub, 0, sizeof(sub));
    sub.type = V4L2_EVENT_SOURCE_CHANGE;
    if (xioctl(mFd, VIDIOC_SUBSCRIBE_EVENT, &sub) < 0) {
        ALOGW("VIDIOC_SUBSCRIBE_EVENT(SOURCE_CHANGE) failed: %s", strerror(errno));
    }
    memset(&sub, 0, sizeof(sub));
    sub.type = V4L2_EVENT_EOS;
    if (xioctl(mFd, VIDIOC_SUBSCRIBE_EVENT, &sub) < 0) {
        ALOGW("VIDIOC_SUBSCRIBE_EVENT(EOS) failed: %s", strerror(errno));
    }

    struct v4l2_format fmt;
    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    fmt.fmt.pix.width = mWidth > 0 ? mWidth : 320;
    fmt.fmt.pix.height = mHeight > 0 ? mHeight : 240;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_H264;
    fmt.fmt.pix.field = V4L2_FIELD_NONE;
    fmt.fmt.pix.sizeimage = kInputBufSize;
    if (xioctl(mFd, VIDIOC_S_FMT, &fmt) < 0) {
        ALOGE("VIDIOC_S_FMT(OUTPUT H264) failed: %s", strerror(errno));
        teardownV4L2();
        mV4l2Failed = true;
        return false;
    }

    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = mWidth > 0 ? mWidth : 320;
    fmt.fmt.pix.height = mHeight > 0 ? mHeight : 240;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUV420;
    fmt.fmt.pix.field = V4L2_FIELD_NONE;
    if (xioctl(mFd, VIDIOC_S_FMT, &fmt) < 0) {
        ALOGE("VIDIOC_S_FMT(CAPTURE YUV420) failed: %s", strerror(errno));
        teardownV4L2();
        mV4l2Failed = true;
        return false;
    }
    mCapWidth = fmt.fmt.pix.width;
    mCapHeight = fmt.fmt.pix.height;
    mCapSizeImage = fmt.fmt.pix.sizeimage;

    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof(req));
    req.count = kNumInputBuffers;
    req.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    req.memory = V4L2_MEMORY_MMAP;
    if (xioctl(mFd, VIDIOC_REQBUFS, &req) < 0 || req.count == 0) {
        ALOGE("VIDIOC_REQBUFS(OUTPUT) failed: %s", strerror(errno));
        teardownV4L2();
        mV4l2Failed = true;
        return false;
    }

    uint32_t outCount = req.count > kNumInputBuffers ? kNumInputBuffers : req.count;
    for (uint32_t i = 0; i < outCount; ++i) {
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));
        buf.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (xioctl(mFd, VIDIOC_QUERYBUF, &buf) < 0) {
            ALOGE("VIDIOC_QUERYBUF(OUTPUT %u) failed: %s", i, strerror(errno));
            teardownV4L2();
            mV4l2Failed = true;
            return false;
        }
        void *addr = mmap(nullptr, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED,
                          mFd, buf.m.offset);
        if (addr == MAP_FAILED) {
            ALOGE("mmap(OUTPUT %u) failed: %s", i, strerror(errno));
            teardownV4L2();
            mV4l2Failed = true;
            return false;
        }
        mOutBufs[i].addr = addr;
        mOutBufs[i].length = buf.length;
        mOutBufs[i].queued = false;
    }

    if (!allocAndQueueCapture()) {
        teardownV4L2();
        mV4l2Failed = true;
        return false;
    }

    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    if (xioctl(mFd, VIDIOC_STREAMON, &type) < 0) {
        ALOGE("VIDIOC_STREAMON(OUTPUT) failed: %s", strerror(errno));
        teardownV4L2();
        mV4l2Failed = true;
        return false;
    }

    type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(mFd, VIDIOC_STREAMON, &type) < 0) {
        ALOGE("VIDIOC_STREAMON(CAPTURE) failed: %s", strerror(errno));
        teardownV4L2();
        mV4l2Failed = true;
        return false;
    }

    mV4l2Started = true;
    ALOGI("Venezia H.264 V4L2 M2M decoder started (cap=%ux%u)", mCapWidth, mCapHeight);
    return true;
}

void VitaVeneziaAVCDec::teardownV4L2() {
    if (mFd >= 0) {
        if (mV4l2Started) {
            enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
            xioctl(mFd, VIDIOC_STREAMOFF, &type);
            type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            xioctl(mFd, VIDIOC_STREAMOFF, &type);
        }
    }

    for (uint32_t i = 0; i < kNumInputBuffers; ++i) {
        if (mOutBufs[i].addr != nullptr) {
            munmap(mOutBufs[i].addr, mOutBufs[i].length);
            mOutBufs[i].addr = nullptr;
            mOutBufs[i].length = 0;
        }
        mOutBufs[i].queued = false;
    }

    releaseCaptureBuffers();

    if (mFd >= 0) {
        struct v4l2_requestbuffers req;
        memset(&req, 0, sizeof(req));
        req.count = 0;
        req.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
        req.memory = V4L2_MEMORY_MMAP;
        xioctl(mFd, VIDIOC_REQBUFS, &req);

        close(mFd);
        mFd = -1;
    }

    mV4l2Started = false;
    mInFlightFrames = 0;
}

bool VitaVeneziaAVCDec::reconfigureCapture(bool *portWillReset) {
    *portWillReset = false;

    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    xioctl(mFd, VIDIOC_STREAMOFF, &type);
    releaseCaptureBuffers();

    struct v4l2_format fmt;
    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(mFd, VIDIOC_G_FMT, &fmt) < 0) {
        ALOGE("VIDIOC_G_FMT(CAPTURE) after SOURCE_CHANGE failed: %s", strerror(errno));
        return false;
    }
    mCapWidth = fmt.fmt.pix.width;
    mCapHeight = fmt.fmt.pix.height;
    mCapSizeImage = fmt.fmt.pix.sizeimage;

    uint32_t cropW = mCapWidth;
    uint32_t cropH = mCapHeight;
    struct v4l2_selection sel;
    memset(&sel, 0, sizeof(sel));
    sel.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    sel.target = V4L2_SEL_TGT_COMPOSE;
    if (xioctl(mFd, VIDIOC_G_SELECTION, &sel) == 0 &&
        sel.r.width > 0 && sel.r.height > 0) {
        cropW = sel.r.width;
        cropH = sel.r.height;
    }

    mCropLeft = 0;
    mCropTop = 0;
    mCropWidth = cropW;
    mCropHeight = cropH;

    ALOGI("Venezia SOURCE_CHANGE: coded=%ux%u crop=%ux%u",
          mCapWidth, mCapHeight, mCropWidth, mCropHeight);

    handlePortSettingsChange(portWillReset, mCapWidth, mCapHeight, kCropChanged);

    if (!allocAndQueueCapture()) {
        return false;
    }
    if (xioctl(mFd, VIDIOC_STREAMON, &type) < 0) {
        ALOGE("VIDIOC_STREAMON(CAPTURE) after SOURCE_CHANGE failed: %s", strerror(errno));
        return false;
    }
    return true;
}

void VitaVeneziaAVCDec::reclaimOutputBuffers() {
    if (!mV4l2Started) {
        return;
    }
    for (;;) {
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));
        buf.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
        buf.memory = V4L2_MEMORY_MMAP;
        if (xioctl(mFd, VIDIOC_DQBUF, &buf) < 0) {
            break;
        }
        if (buf.index < kNumInputBuffers) {
            mOutBufs[buf.index].queued = false;
        }
    }
}

int VitaVeneziaAVCDec::findFreeOutputSlot() const {
    for (int i = 0; i < kNumInputBuffers; ++i) {
        if (mOutBufs[i].addr != nullptr && !mOutBufs[i].queued) {
            return i;
        }
    }
    return -1;
}

bool VitaVeneziaAVCDec::queueInputToV4L2(const uint8_t *data, size_t len, int64_t timestampUs) {
    reclaimOutputBuffers();
    int slot = findFreeOutputSlot();
    if (slot < 0) {
        struct pollfd pfd;
        memset(&pfd, 0, sizeof(pfd));
        pfd.fd = mFd;
        pfd.events = POLLOUT | POLLPRI;
        struct timespec ts = { 0, 20000000L };
        ppoll(&pfd, 1, &ts, nullptr);
        reclaimOutputBuffers();
        slot = findFreeOutputSlot();
        if (slot < 0) {
            return false;
        }
    }

    size_t copyLen = len;
    if (copyLen > mOutBufs[slot].length) {
        ALOGW("Input AU (%zu) exceeds OUTPUT buffer (%zu), truncating",
              copyLen, mOutBufs[slot].length);
        copyLen = mOutBufs[slot].length;
    }

    if (copyLen > 0 && data != nullptr) {
        memcpy(mOutBufs[slot].addr, data, copyLen);
    }

    struct v4l2_buffer buf;
    memset(&buf, 0, sizeof(buf));
    buf.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index = static_cast<uint32_t>(slot);
    buf.bytesused = static_cast<uint32_t>(copyLen);
    if (timestampUs >= 0) {
        buf.timestamp.tv_sec = static_cast<time_t>(timestampUs / 1000000LL);
        buf.timestamp.tv_usec = static_cast<suseconds_t>(timestampUs % 1000000LL);
    }

    if (xioctl(mFd, VIDIOC_QBUF, &buf) < 0) {
        ALOGE("VIDIOC_QBUF(OUTPUT %d, len=%zu) failed: %s", slot, copyLen, strerror(errno));
        return false;
    }

    mOutBufs[slot].queued = true;
    return true;
}

bool VitaVeneziaAVCDec::handleEvents(bool *portWillReset) {
    *portWillReset = false;
    for (;;) {
        struct v4l2_event ev;
        memset(&ev, 0, sizeof(ev));
        if (xioctl(mFd, VIDIOC_DQEVENT, &ev) < 0) {
            if (errno == ENOENT || errno == EAGAIN) {
                return true;
            }
            ALOGE("VIDIOC_DQEVENT failed: %s", strerror(errno));
            return false;
        }
        if (ev.type == V4L2_EVENT_SOURCE_CHANGE) {
            if (!reconfigureCapture(portWillReset)) {
                return false;
            }
            if (*portWillReset) {
                return true;
            }
        } else if (ev.type == V4L2_EVENT_EOS) {
            mV4l2EosReached = true;
        }
    }
}

bool VitaVeneziaAVCDec::dequeueOneFrame(List<BufferInfo *> &outQueue, bool *emitted) {
    *emitted = false;
    if (outQueue.empty()) {
        return true;
    }

    struct v4l2_buffer buf;
    memset(&buf, 0, sizeof(buf));
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    if (xioctl(mFd, VIDIOC_DQBUF, &buf) < 0) {
        if (isFatalFdError(errno)) {
            ALOGE("VIDIOC_DQBUF(CAPTURE) failed: %s", strerror(errno));
            return false;
        }
        return true;
    }

    if (buf.index >= kNumOutputBuffers || mCapBufs[buf.index].addr == nullptr) {
        return false;
    }
    mCapBufs[buf.index].queued = false;

    List<BufferInfo *>::iterator outIt = outQueue.begin();
    BufferInfo *outInfo = *outIt;
    OMX_BUFFERHEADERTYPE *outHeader = outInfo->mHeader;

    if (buf.bytesused == 0 || (buf.flags & V4L2_BUF_FLAG_LAST)) {
        mV4l2EosReached = true;
        outHeader->nFilledLen = 0;
        outHeader->nOffset = 0;
        outHeader->nFlags = OMX_BUFFERFLAG_EOS;
        outHeader->nTimeStamp = 0;
        mSentEOS = true;
        outQueue.erase(outIt);
        outInfo->mOwnedByUs = false;
        notifyFillBufferDone(outHeader);
        *emitted = true;
        return true;
    }

    size_t ySize = static_cast<size_t>(mCapWidth) * static_cast<size_t>(mCapHeight);
    size_t uvSize = ySize / 4;
    if (mNativeBuffersEnabled) {
        if (buf.bytesused >= ySize + uvSize * 2) {
            const uint8_t *srcY = static_cast<const uint8_t *>(mCapBufs[buf.index].addr);
            const uint8_t *srcU = srcY + ySize;
            const uint8_t *srcV = srcU + uvSize;
            buffer_handle_t handle = reinterpret_cast<buffer_handle_t>(outHeader->pBuffer);
            if (writeFrameToGraphicBuffer(handle, srcY, srcU, srcV)) {
                outHeader->nFilledLen = outHeader->nAllocLen > 0 ? outHeader->nAllocLen : 1;
                outHeader->nOffset = 0;
                outHeader->nFlags = 0;
                outHeader->nTimeStamp = static_cast<OMX_TICKS>(buf.timestamp.tv_sec) * 1000000LL +
                                        static_cast<OMX_TICKS>(buf.timestamp.tv_usec);
                if (mInFlightFrames > 0) {
                    mInFlightFrames--;
                }
                outQueue.erase(outIt);
                outInfo->mOwnedByUs = false;
                notifyFillBufferDone(outHeader);
                *emitted = true;
            }
        } else {
            ALOGW("Capture frame too small for ANWBuffer: bytesused=%u ySize=%zu",
                  buf.bytesused, ySize);
        }
    } else {
        size_t expectedDst = (static_cast<size_t>(outputBufferWidth()) *
                              static_cast<size_t>(outputBufferHeight()) * 3) / 2;
        if (buf.bytesused >= ySize + uvSize * 2 && outHeader->nAllocLen >= expectedDst) {
            const uint8_t *srcY = static_cast<const uint8_t *>(mCapBufs[buf.index].addr);
            const uint8_t *srcU = srcY + ySize;
            const uint8_t *srcV = srcU + uvSize;
            copyYV12FrameToOutputBuffer(
                    outHeader->pBuffer, srcY, srcU, srcV,
                    mCapWidth, mCapWidth / 2, mCapWidth / 2);
            outHeader->nFilledLen = static_cast<OMX_U32>(expectedDst);
            outHeader->nOffset = 0;
            outHeader->nFlags = 0;
            outHeader->nTimeStamp = static_cast<OMX_TICKS>(buf.timestamp.tv_sec) * 1000000LL +
                                    static_cast<OMX_TICKS>(buf.timestamp.tv_usec);
            if (mInFlightFrames > 0) {
                mInFlightFrames--;
            }
            outQueue.erase(outIt);
            outInfo->mOwnedByUs = false;
            notifyFillBufferDone(outHeader);
            *emitted = true;
        } else {
            ALOGW("Capture frame size mismatch: bytesused=%u ySize=%zu allocLen=%u expected=%zu",
                  buf.bytesused, ySize, outHeader->nAllocLen, expectedDst);
        }
    }

    if (xioctl(mFd, VIDIOC_QBUF, &buf) == 0) {
        mCapBufs[buf.index].queued = true;
    } else {
        ALOGW("VIDIOC_QBUF(CAPTURE %u) re-queue failed: %s", buf.index, strerror(errno));
    }

    return true;
}

bool VitaVeneziaAVCDec::drainEventsAndFrames(List<BufferInfo *> &outQueue, bool waitForEOS) {
    int maxPolls = waitForEOS ? 60 : 1;
    for (int i = 0; i < maxPolls; ++i) {
        bool portWillReset = false;
        if (!handleEvents(&portWillReset)) {
            return false;
        }
        if (portWillReset) {
            return true;
        }

        while (!outQueue.empty()) {
            bool emitted = false;
            if (!dequeueOneFrame(outQueue, &emitted)) {
                return false;
            }
            if (!emitted) {
                break;
            }
            if (mSentEOS) {
                return true;
            }
        }

        if (mV4l2EosReached && !mSentEOS && !outQueue.empty()) {
            List<BufferInfo *>::iterator outIt = outQueue.begin();
            BufferInfo *outInfo = *outIt;
            OMX_BUFFERHEADERTYPE *outHeader = outInfo->mHeader;
            outHeader->nFilledLen = 0;
            outHeader->nOffset = 0;
            outHeader->nFlags = OMX_BUFFERFLAG_EOS;
            outHeader->nTimeStamp = 0;
            mSentEOS = true;
            outQueue.erase(outIt);
            outInfo->mOwnedByUs = false;
            notifyFillBufferDone(outHeader);
            return true;
        }

        if (mSentEOS || outQueue.empty()) {
            return true;
        }

        if (!waitForEOS && mInFlightFrames == 0) {
            return true;
        }

        struct pollfd pfd;
        memset(&pfd, 0, sizeof(pfd));
        pfd.fd = mFd;
        pfd.events = POLLIN | POLLPRI;
        struct timespec ts = { 0, 20000000L };
        int pr = ppoll(&pfd, 1, &ts, nullptr);
        if (pr <= 0) {
            if (!waitForEOS) {
                return true;
            }
            continue;
        }
    }
    return true;
}

void VitaVeneziaAVCDec::onQueueFilled(OMX_U32 /* portIndex */) {
    if (mV4l2Failed || mOutputPortSettingsChange != NONE) {
        return;
    }

    List<BufferInfo *> &inQueue = getPortQueue(kInputPortIndex);
    List<BufferInfo *> &outQueue = getPortQueue(kOutputPortIndex);

    if (!mV4l2Started) {
        if (inQueue.empty()) {
            return;
        }
        if (!ensureV4L2Started()) {
            notify(OMX_EventError, OMX_ErrorHardware, 0, nullptr);
            return;
        }
    }

    reclaimOutputBuffers();

    while (!inQueue.empty() && !mReceivedEOS) {
        List<BufferInfo *>::iterator inIt = inQueue.begin();
        BufferInfo *inInfo = *inIt;
        OMX_BUFFERHEADERTYPE *inHeader = inInfo->mHeader;

        const uint8_t *payload = inHeader->pBuffer + inHeader->nOffset;
        size_t len = inHeader->nFilledLen;
        bool isCsd = (inHeader->nFlags & OMX_BUFFERFLAG_CODECCONFIG) != 0;
        bool isEos = (inHeader->nFlags & OMX_BUFFERFLAG_EOS) != 0;

        if (len > 0) {
            if (isCsd) {
                if (mSawVclSinceCsd) {
                    mCsdData.clear();
                    mSawVclSinceCsd = false;
                }
                mCsdData.insert(mCsdData.end(), payload, payload + len);
                if (!queueInputToV4L2(payload, len, inHeader->nTimeStamp)) {
                    break;
                }
            } else {
                bool queued = false;
                if (mNeedCsdResend && !mCsdData.empty() &&
                    mCsdData.size() + len <= kInputBufSize) {
                    std::vector<uint8_t> combined;
                    combined.reserve(mCsdData.size() + len);
                    combined.insert(combined.end(), mCsdData.begin(), mCsdData.end());
                    combined.insert(combined.end(), payload, payload + len);
                    queued = queueInputToV4L2(combined.data(), combined.size(),
                                               inHeader->nTimeStamp);
                    if (queued) {
                        mNeedCsdResend = false;
                    }
                } else {
                    queued = queueInputToV4L2(payload, len, inHeader->nTimeStamp);
                    if (queued) {
                        mNeedCsdResend = false;
                    }
                }
                if (!queued) {
                    break;
                }
                if (containsVclNal(payload, len)) {
                    mSawVclSinceCsd = true;
                    mInFlightFrames++;
                }
            }
        }

        if (isEos) {
            struct v4l2_decoder_cmd cmd;
            memset(&cmd, 0, sizeof(cmd));
            cmd.cmd = V4L2_DEC_CMD_STOP;
            if (xioctl(mFd, VIDIOC_DECODER_CMD, &cmd) < 0) {
                ALOGW("VIDIOC_DECODER_CMD(STOP) failed: %s", strerror(errno));
                mV4l2EosReached = true;
            }
            mReceivedEOS = true;
        }

        inQueue.erase(inIt);
        inInfo->mOwnedByUs = false;
        notifyEmptyBufferDone(inHeader);

        if (!drainEventsAndFrames(outQueue, false)) {
            notify(OMX_EventError, OMX_ErrorHardware, 0, nullptr);
            return;
        }
        if (mOutputPortSettingsChange != NONE) {
            return;
        }
    }

    if (!drainEventsAndFrames(outQueue, mReceivedEOS && !mSentEOS)) {
        notify(OMX_EventError, OMX_ErrorHardware, 0, nullptr);
    }
}

void VitaVeneziaAVCDec::onPortFlushCompleted(OMX_U32 portIndex) {
    if (portIndex == kInputPortIndex && mV4l2Started) {
        enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
        xioctl(mFd, VIDIOC_STREAMOFF, &type);
        type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        xioctl(mFd, VIDIOC_STREAMOFF, &type);

        for (uint32_t i = 0; i < kNumInputBuffers; ++i) {
            mOutBufs[i].queued = false;
        }
        for (uint32_t i = 0; i < kNumOutputBuffers; ++i) {
            if (mCapBufs[i].addr != nullptr) {
                struct v4l2_buffer buf;
                memset(&buf, 0, sizeof(buf));
                buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
                buf.memory = V4L2_MEMORY_MMAP;
                buf.index = i;
                mCapBufs[i].queued = (xioctl(mFd, VIDIOC_QBUF, &buf) == 0);
            }
        }

        type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
        xioctl(mFd, VIDIOC_STREAMON, &type);
        type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        xioctl(mFd, VIDIOC_STREAMON, &type);

        mReceivedEOS = false;
        mV4l2EosReached = false;
        mSentEOS = false;
        mInFlightFrames = 0;
        mNeedCsdResend = true;
    }
}

void VitaVeneziaAVCDec::onReset() {
    SoftVideoDecoderOMXComponent::onReset();
    teardownV4L2();
    mReceivedEOS = false;
    mV4l2EosReached = false;
    mSentEOS = false;
    mSawVclSinceCsd = false;
    mNeedCsdResend = false;
    mCsdData.clear();
}

}  // namespace android
