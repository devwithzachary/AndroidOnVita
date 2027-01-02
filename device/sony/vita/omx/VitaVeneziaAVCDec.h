#ifndef VITA_VENEZIA_AVC_DEC_H_
#define VITA_VENEZIA_AVC_DEC_H_

#include <media/stagefright/omx/SoftVideoDecoderOMXComponent.h>
#include <stddef.h>
#include <stdint.h>
#include <vector>

namespace android {

struct VitaVeneziaAVCDec : public SoftVideoDecoderOMXComponent {
    VitaVeneziaAVCDec(const char *name,
                      const OMX_CALLBACKTYPE *callbacks,
                      OMX_PTR appData,
                      OMX_COMPONENTTYPE **component);

protected:
    virtual ~VitaVeneziaAVCDec();

    virtual void onQueueFilled(OMX_U32 portIndex) override;
    virtual void onPortFlushCompleted(OMX_U32 portIndex) override;
    virtual void onReset() override;

private:
    enum {
        kNumInputBuffers = 4,
        kNumOutputBuffers = 4,
        kInputBufSize = 1024 * 1024,
    };

    struct MappedBuffer {
        void *addr = nullptr;
        size_t length = 0;
        bool queued = false;
    };

    int mFd;
    bool mV4l2Started;
    bool mV4l2Failed;
    bool mReceivedEOS;
    bool mV4l2EosReached;
    bool mSentEOS;
    bool mSawVclSinceCsd;
    bool mNeedCsdResend;

    uint32_t mCapWidth;
    uint32_t mCapHeight;
    uint32_t mCapSizeImage;
    uint32_t mInFlightFrames;

    MappedBuffer mOutBufs[kNumInputBuffers];
    MappedBuffer mCapBufs[kNumOutputBuffers];
    std::vector<uint8_t> mCsdData;

    bool ensureV4L2Started();
    void teardownV4L2();
    bool allocAndQueueCapture();
    void releaseCaptureBuffers();
    bool reconfigureCapture(bool *portWillReset);

    void reclaimOutputBuffers();
    int findFreeOutputSlot() const;
    bool queueInputToV4L2(const uint8_t *data, size_t len, int64_t timestampUs);
    bool drainEventsAndFrames(List<BufferInfo *> &outQueue, bool waitForEOS);
    bool handleEvents(bool *portWillReset);
    bool dequeueOneFrame(List<BufferInfo *> &outQueue, bool *emitted);
    static bool containsVclNal(const uint8_t *data, size_t len);
    static bool isFatalFdError(int err);

    DISALLOW_EVIL_CONSTRUCTORS(VitaVeneziaAVCDec);
};

}  // namespace android

#endif  // VITA_VENEZIA_AVC_DEC_H_
