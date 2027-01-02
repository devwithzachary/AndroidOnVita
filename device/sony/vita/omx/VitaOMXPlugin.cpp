#define LOG_TAG "VitaOMXPlugin"
#include <utils/Log.h>

#include <media/hardware/OMXPluginBase.h>
#include <media/stagefright/omx/SoftOMXComponent.h>
#include <string.h>
#include <unistd.h>

#include "VitaVeneziaAVCDec.h"

namespace android {

namespace {

static const char *kComponentName = "OMX.vita.video.decoder.avc";
static const char *kComponentRole = "video_decoder.avc";

static bool isVeneziaFirmwarePresent() {
    static const char *const kPaths[] = {
        "/dev/firmware/venezia/vipimg.bin",
        "/vita_storage/android/firmware/venezia/vipimg.bin",
        "/vita_storage/linux/firmware/venezia/vipimg.bin",
    };
    for (size_t i = 0; i < sizeof(kPaths) / sizeof(kPaths[0]); ++i) {
        if (access(kPaths[i], R_OK) == 0) {
            return true;
        }
    }
    return false;
}

class VitaOMXPlugin : public OMXPluginBase {
public:
    VitaOMXPlugin() {}
    virtual ~VitaOMXPlugin() {}

    virtual OMX_ERRORTYPE makeComponentInstance(
            const char *name,
            const OMX_CALLBACKTYPE *callbacks,
            OMX_PTR appData,
            OMX_COMPONENTTYPE **component) override {
        if (name == nullptr || strcmp(name, kComponentName) != 0) {
            return OMX_ErrorInvalidComponentName;
        }

        if (access("/dev/video0", R_OK | W_OK) != 0) {
            ALOGI("Venezia V4L2 node /dev/video0 unavailable; falling back to software decoder");
            return OMX_ErrorInsufficientResources;
        }

        if (!isVeneziaFirmwarePresent()) {
            ALOGI("Venezia firmware vipimg.bin not extracted; falling back to software decoder");
            return OMX_ErrorInsufficientResources;
        }

        sp<SoftOMXComponent> codec =
                new VitaVeneziaAVCDec(name, callbacks, appData, component);
        if (codec == nullptr) {
            return OMX_ErrorInsufficientResources;
        }

        OMX_ERRORTYPE err = codec->initCheck();
        if (err != OMX_ErrorNone) {
            return err;
        }

        codec->incStrong(this);
        ALOGI("Created %s instance", kComponentName);
        return OMX_ErrorNone;
    }

    virtual OMX_ERRORTYPE destroyComponentInstance(
            OMX_COMPONENTTYPE *component) override {
        if (component == nullptr || component->pComponentPrivate == nullptr) {
            return OMX_ErrorBadParameter;
        }
        SoftOMXComponent *me =
                static_cast<SoftOMXComponent *>(component->pComponentPrivate);
        me->prepareForDestruction();
        me->decStrong(this);
        return OMX_ErrorNone;
    }

    virtual OMX_ERRORTYPE enumerateComponents(
            OMX_STRING name,
            size_t size,
            OMX_U32 index) override {
        if (index > 0) {
            return OMX_ErrorNoMore;
        }
        if (name == nullptr || size < strlen(kComponentName) + 1) {
            return OMX_ErrorBadParameter;
        }
        strncpy(name, kComponentName, size - 1);
        name[size - 1] = '\0';
        return OMX_ErrorNone;
    }

    virtual OMX_ERRORTYPE getRolesOfComponent(
            const char *name,
            Vector<String8> *roles) override {
        if (name == nullptr || roles == nullptr || strcmp(name, kComponentName) != 0) {
            return OMX_ErrorInvalidComponentName;
        }
        roles->clear();
        roles->push(String8(kComponentRole));
        return OMX_ErrorNone;
    }
};

}  // namespace

extern "C" OMXPluginBase *createOMXPlugin() {
    return new VitaOMXPlugin();
}

}  // namespace android
