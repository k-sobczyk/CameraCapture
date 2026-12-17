/**
 * @file fake_v4l2.h
 * @brief In-memory camera used instead of a real /dev/video* device in tests.
 *
 * FakeV4L2 models the part of the V4L2 driver that ccap relies on: device nodes, formats,
 * mmap buffers and the queue/dequeue cycle. It never calls the system. Any request can be
 * made to fail with a chosen errno, and open descriptors and mappings are counted so tests
 * can detect leaks.
 */

#pragma once

#include "ccap_v4l2_io.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <linux/videodev2.h>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ccap_test {

struct FakeFormat {
    uint32_t fourcc;
    std::vector<std::pair<uint32_t, uint32_t>> sizes; ///< Discrete sizes. Empty means a stepwise range 160x120..1920x1080.
};

struct FakeCamera {
    std::string path = "/dev/video0";
    std::string card = "Fake Camera";
    uint32_t capabilities = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;

    /// The first format and its first size are active until the client changes them.
    std::vector<FakeFormat> formats = {
        { V4L2_PIX_FMT_YUYV, { { 640, 480 }, { 1280, 720 } } },
        { V4L2_PIX_FMT_NV12, { { 640, 480 }, { 1280, 720 } } },
    };

    /// Frames are a single solid color. The default is red in BT.601.
    uint8_t y = 76, u = 84, v = 255;
};

class FakeV4L2 final : public ccap::V4L2Io {
public:
    FakeV4L2() = default;
    explicit FakeV4L2(FakeCamera camera) { addCamera(std::move(camera)); }

    void addCamera(FakeCamera camera);

    /// Make every further request of this kind fail with the given errno, e.g. failIoctl(VIDIOC_STREAMON, EBUSY).
    void failIoctl(unsigned long request, int error);
    void failOpen(int error);
    void failMmap(int error);

    /// No more frames arrive, as with a stalled sensor.
    void stallFrames();

    /// Upper limit for the number of buffers granted by VIDIOC_REQBUFS.
    void limitBuffers(uint32_t count);

    int openDescriptors() const;
    int activeMappings() const;
    int requestCount(unsigned long request) const;

    std::vector<std::string> listVideoNodes() override;
    int open(const char* path, int flags) override;
    int close(int fd) override;
    int ioctl(int fd, unsigned long request, void* arg) override;
    void* mmap(size_t length, int prot, int flags, int fd, off_t offset) override;
    int munmap(void* addr, size_t length) override;
    int poll(pollfd* fds, nfds_t count, int timeoutMs) override;

private:
    struct Device {
        FakeCamera camera;
        v4l2_pix_format format{};
        std::vector<std::vector<uint8_t>> buffers;
        std::deque<uint32_t> queue;
        bool streaming = false;
    };

    Device* deviceFor(int fd);
    int handle(Device& device, unsigned long request, void* arg);

    mutable std::mutex m_mutex;
    mutable std::condition_variable m_changed;
    std::vector<std::unique_ptr<Device>> m_devices;
    std::map<int, Device*> m_descriptors;
    std::set<void*> m_mappings;
    std::map<unsigned long, int> m_ioctlErrors;
    std::map<unsigned long, int> m_requestCounts;
    int m_openError = 0;
    int m_mmapError = 0;
    uint32_t m_maxBuffers = 32;
    bool m_stalled = false;
    int m_nextFd = 1000;
};

/// Installs a fake for the lifetime of this object, so ccap::Provider uses it instead of real cameras.
class ScopedFakeV4L2 {
public:
    explicit ScopedFakeV4L2(std::shared_ptr<FakeV4L2> fake) { ccap::setV4L2Io(std::move(fake)); }
    ~ScopedFakeV4L2() { ccap::setV4L2Io(nullptr); }
    ScopedFakeV4L2(const ScopedFakeV4L2&) = delete;
    ScopedFakeV4L2& operator=(const ScopedFakeV4L2&) = delete;
};

} // namespace ccap_test
