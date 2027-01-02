/* SPDX-License-Identifier: MIT */
/*
 * Binderized android.hardware.bluetooth@1.0::IBluetoothHci service for
 * PlayStation Vita (Marvell SD8787 btmrvl_sdio over HCI_CHANNEL_USER).
 */

#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#include <android/hardware/bluetooth/1.0/IBluetoothHci.h>
#include <hidl/HidlTransportSupport.h>
#include <log/log.h>

#ifndef AF_BLUETOOTH
#define AF_BLUETOOTH 31
#endif
#ifndef BTPROTO_HCI
#define BTPROTO_HCI 1
#endif
#ifndef HCI_CHANNEL_RAW
#define HCI_CHANNEL_RAW 0
#endif
#ifndef HCI_CHANNEL_USER
#define HCI_CHANNEL_USER 1
#endif
#ifndef HCIDEVDOWN
#define HCIDEVDOWN _IOW('H', 202, int)
#endif

struct sockaddr_hci {
    sa_family_t hci_family;
    unsigned short hci_dev;
    unsigned short hci_channel;
};

namespace {

constexpr uint8_t kHciCmd = 0x01;
constexpr uint8_t kHciAcl = 0x02;
constexpr uint8_t kHciSco = 0x03;
constexpr uint8_t kHciEvent = 0x04;
constexpr unsigned short kHciDevId = 0;

using ::android::sp;
using ::android::wp;
using ::android::hardware::configureRpcThreadpool;
using ::android::hardware::hidl_death_recipient;
using ::android::hardware::hidl_vec;
using ::android::hardware::joinRpcThreadpool;
using ::android::hardware::Return;
using ::android::hardware::Void;
using ::android::hardware::bluetooth::V1_0::IBluetoothHci;
using ::android::hardware::bluetooth::V1_0::IBluetoothHciCallbacks;
using ::android::hardware::bluetooth::V1_0::Status;

class VitaBluetoothHci : public IBluetoothHci {
public:
    VitaBluetoothHci() = default;
    ~VitaBluetoothHci() override { closeInternal(); }

    Return<void> initialize(const sp<IBluetoothHciCallbacks>& callback) override {
        if (callback == nullptr) {
            ALOGE("initialize called with null callback");
            return Void();
        }

        closeInternal();

        int hciFd = openHciUserChannel();
        if (hciFd < 0) {
            ALOGE("Failed to open hci%u HCI_CHANNEL_USER: %s",
                  static_cast<unsigned>(kHciDevId), strerror(-hciFd));
            callback->initializationComplete(Status::INITIALIZATION_ERROR);
            return Void();
        }

        int wakeFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (wakeFd < 0) {
            int err = errno;
            ::close(hciFd);
            ALOGE("eventfd failed: %s", strerror(err));
            callback->initializationComplete(Status::INITIALIZATION_ERROR);
            return Void();
        }

        {
            std::lock_guard<std::mutex> lk(mLock);
            mHciFd = hciFd;
            mWakeFd = wakeFd;
            mCallback = callback;
            mDeathRecipient = new DeathRecipient(this);
            mCallback->linkToDeath(mDeathRecipient, 0);
            mRunning.store(true);
            mReadThread = std::thread(&VitaBluetoothHci::readerLoop, this, hciFd, wakeFd);
        }

        ALOGI("Bound hci%u via HCI_CHANNEL_USER", static_cast<unsigned>(kHciDevId));
        callback->initializationComplete(Status::SUCCESS);
        return Void();
    }

    Return<void> sendHciCommand(const hidl_vec<uint8_t>& command) override {
        sendPacket(kHciCmd, command);
        return Void();
    }

    Return<void> sendAclData(const hidl_vec<uint8_t>& data) override {
        sendPacket(kHciAcl, data);
        return Void();
    }

    Return<void> sendScoData(const hidl_vec<uint8_t>& data) override {
        sendPacket(kHciSco, data);
        return Void();
    }

    Return<void> close() override {
        closeInternal();
        return Void();
    }

private:
    class DeathRecipient : public hidl_death_recipient {
    public:
        explicit DeathRecipient(VitaBluetoothHci* owner) : mOwner(owner) {}
        void serviceDied(uint64_t /*cookie*/,
                         const wp<::android::hidl::base::V1_0::IBase>& /*who*/) override {
            ALOGW("Bluetooth client died; closing hci%u", static_cast<unsigned>(kHciDevId));
            mOwner->closeInternal();
        }

    private:
        VitaBluetoothHci* mOwner;
    };

    static void bringHciDown() {
        int ctl = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
        if (ctl < 0) {
            return;
        }
        struct sockaddr_hci addr {};
        addr.hci_family = AF_BLUETOOTH;
        addr.hci_dev = kHciDevId;
        addr.hci_channel = HCI_CHANNEL_RAW;
        if (bind(ctl, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0) {
            if (ioctl(ctl, HCIDEVDOWN, static_cast<int>(kHciDevId)) < 0 &&
                errno != EALREADY && errno != ENODEV) {
                ALOGW("HCIDEVDOWN(hci%u) failed: %s",
                      static_cast<unsigned>(kHciDevId), strerror(errno));
            }
        }
        ::close(ctl);
    }

    static int openHciUserChannel() {
        bringHciDown();

        int lastErr = EBUSY;
        for (int attempt = 0; attempt < 10; ++attempt) {
            int fd = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
            if (fd < 0) {
                return -errno;
            }
            struct sockaddr_hci addr {};
            addr.hci_family = AF_BLUETOOTH;
            addr.hci_dev = kHciDevId;
            addr.hci_channel = HCI_CHANNEL_USER;
            if (bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0) {
                return fd;
            }
            lastErr = errno;
            ::close(fd);
            if (lastErr != EBUSY && lastErr != ENODEV) {
                return -lastErr;
            }
            usleep(50000);
        }
        return -lastErr;
    }

    void sendPacket(uint8_t type, const hidl_vec<uint8_t>& payload) {
        if (payload.size() == 0) {
            return;
        }

        std::lock_guard<std::mutex> wlk(mWriteLock);
        int fd = -1;
        {
            std::lock_guard<std::mutex> lk(mLock);
            fd = mHciFd;
        }
        if (fd < 0) {
            return;
        }

        std::vector<uint8_t> pkt(1U + payload.size());
        pkt[0] = type;
        memcpy(pkt.data() + 1U, payload.data(), payload.size());

        ssize_t written;
        do {
            written = ::write(fd, pkt.data(), pkt.size());
        } while (written < 0 && errno == EINTR);

        if (written < 0) {
            ALOGW("HCI write type=0x%02x len=%zu failed: %s",
                  static_cast<unsigned>(type), pkt.size(), strerror(errno));
        }
    }

    void readerLoop(int hciFd, int wakeFd) {
        std::vector<uint8_t> buf(4096);
        struct pollfd fds[2];
        fds[0].fd = hciFd;
        fds[0].events = POLLIN;
        fds[1].fd = wakeFd;
        fds[1].events = POLLIN;

        while (mRunning.load()) {
            fds[0].revents = 0;
            fds[1].revents = 0;
            int pr = ::poll(fds, 2, -1);
            if (pr < 0) {
                if (errno == EINTR) {
                    continue;
                }
                ALOGE("HCI poll error: %s", strerror(errno));
                break;
            }
            if ((fds[1].revents & POLLIN) != 0 || !mRunning.load()) {
                break;
            }
            if ((fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                ALOGW("HCI socket hung up (revents=0x%x)", static_cast<unsigned>(fds[0].revents));
                break;
            }
            if ((fds[0].revents & POLLIN) == 0) {
                continue;
            }

            ssize_t n = ::read(hciFd, buf.data(), buf.size());
            if (n < 0) {
                if (errno == EINTR || errno == EAGAIN) {
                    continue;
                }
                ALOGE("HCI read error: %s", strerror(errno));
                break;
            }
            if (n <= 1) {
                if (n == 0) {
                    ALOGW("HCI socket EOF");
                    break;
                }
                continue;
            }

            sp<IBluetoothHciCallbacks> cb;
            {
                std::lock_guard<std::mutex> lk(mLock);
                cb = mCallback;
            }
            if (cb == nullptr) {
                continue;
            }

            hidl_vec<uint8_t> packet;
            packet.setToExternal(buf.data() + 1, static_cast<size_t>(n - 1));
            switch (buf[0]) {
                case kHciEvent:
                    cb->hciEventReceived(packet);
                    break;
                case kHciAcl:
                    cb->aclDataReceived(packet);
                    break;
                case kHciSco:
                    cb->scoDataReceived(packet);
                    break;
                default:
                    ALOGW("Ignoring unknown HCI packet type 0x%02x",
                          static_cast<unsigned>(buf[0]));
                    break;
            }
        }
    }

    void closeInternal() {
        std::thread threadToJoin;
        sp<IBluetoothHciCallbacks> cb;
        sp<DeathRecipient> recipient;
        int hciFd = -1;
        int wakeFd = -1;

        {
            std::lock_guard<std::mutex> lk(mLock);
            mRunning.store(false);
            wakeFd = mWakeFd;
            mWakeFd = -1;
            if (wakeFd >= 0) {
                uint64_t one = 1;
                ssize_t ignored = ::write(wakeFd, &one, sizeof(one));
                (void)ignored;
            }
            if (mReadThread.joinable()) {
                threadToJoin = std::move(mReadThread);
            }
            hciFd = mHciFd;
            mHciFd = -1;
            cb = mCallback;
            mCallback = nullptr;
            recipient = mDeathRecipient;
            mDeathRecipient = nullptr;
        }

        if (threadToJoin.joinable() &&
            threadToJoin.get_id() != std::this_thread::get_id()) {
            threadToJoin.join();
        }
        if (cb != nullptr && recipient != nullptr) {
            cb->unlinkToDeath(recipient);
        }
        if (hciFd >= 0) {
            ::close(hciFd);
        }
        if (wakeFd >= 0) {
            ::close(wakeFd);
        }
    }

    std::mutex mLock;
    std::mutex mWriteLock;
    int mHciFd = -1;
    int mWakeFd = -1;
    std::thread mReadThread;
    std::atomic<bool> mRunning{false};
    sp<IBluetoothHciCallbacks> mCallback;
    sp<DeathRecipient> mDeathRecipient;
};

}  // namespace

int main() {
    configureRpcThreadpool(1, true);
    sp<IBluetoothHci> service = new VitaBluetoothHci();
    ::android::status_t status = service->registerAsService();
    if (status != ::android::OK) {
        ALOGE("Failed to register IBluetoothHci service: %d", status);
        return 1;
    }
    ALOGI("Registered android.hardware.bluetooth@1.0::IBluetoothHci/default");
    joinRpcThreadpool();
    return 0;
}
