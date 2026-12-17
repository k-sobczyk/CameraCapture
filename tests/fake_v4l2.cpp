/**
 * @file fake_v4l2.cpp
 * @brief In-memory camera used instead of a real /dev/video* device in tests.
 */

#include "fake_v4l2.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <sys/mman.h>
#include <thread>

namespace ccap_test {

namespace {

constexpr auto kFrameInterval = std::chrono::milliseconds(2);

int fail(int error) {
    errno = error;
    return -1;
}

void updateLayout(v4l2_pix_format& format) {
    const uint32_t pixels = format.width * format.height;
    switch (format.pixelformat) {
    case V4L2_PIX_FMT_NV12:
    case V4L2_PIX_FMT_YUV420:
        format.bytesperline = format.width;
        format.sizeimage = pixels * 3 / 2;
        break;
    case V4L2_PIX_FMT_RGB24:
    case V4L2_PIX_FMT_BGR24:
        format.bytesperline = format.width * 3;
        format.sizeimage = pixels * 3;
        break;
    case V4L2_PIX_FMT_RGB32:
    case V4L2_PIX_FMT_BGR32:
        format.bytesperline = format.width * 4;
        format.sizeimage = pixels * 4;
        break;
    default: // YUYV, UYVY
        format.bytesperline = format.width * 2;
        format.sizeimage = pixels * 2;
        break;
    }
}

void fillFrame(std::vector<uint8_t>& data, const v4l2_pix_format& format, const FakeCamera& camera) {
    const size_t pixels = static_cast<size_t>(format.width) * format.height;
    switch (format.pixelformat) {
    case V4L2_PIX_FMT_YUYV:
    case V4L2_PIX_FMT_UYVY: {
        const bool lumaFirst = format.pixelformat == V4L2_PIX_FMT_YUYV;
        const uint8_t yuyv[4] = { camera.y, camera.u, camera.y, camera.v };
        const uint8_t uyvy[4] = { camera.u, camera.y, camera.v, camera.y };
        for (size_t i = 0; i + 4 <= data.size(); i += 4) {
            std::memcpy(&data[i], lumaFirst ? yuyv : uyvy, 4);
        }
        break;
    }
    case V4L2_PIX_FMT_NV12:
        std::fill_n(data.begin(), pixels, camera.y);
        for (size_t i = pixels; i + 2 <= data.size(); i += 2) {
            data[i] = camera.u;
            data[i + 1] = camera.v;
        }
        break;
    case V4L2_PIX_FMT_YUV420:
        std::fill_n(data.begin(), pixels, camera.y);
        std::fill_n(data.begin() + pixels, pixels / 4, camera.u);
        std::fill_n(data.begin() + pixels * 5 / 4, pixels / 4, camera.v);
        break;
    default:
        std::fill(data.begin(), data.end(), camera.y);
        break;
    }
}

} // namespace

void FakeV4L2::addCamera(FakeCamera camera) {
    auto device = std::make_unique<Device>();
    if (!camera.formats.empty()) {
        const auto& first = camera.formats.front();
        device->format.pixelformat = first.fourcc;
        device->format.width = first.sizes.empty() ? 640 : first.sizes.front().first;
        device->format.height = first.sizes.empty() ? 480 : first.sizes.front().second;
        updateLayout(device->format);
    }
    device->camera = std::move(camera);

    std::lock_guard<std::mutex> lock(m_mutex);
    m_devices.push_back(std::move(device));
}

void FakeV4L2::failIoctl(unsigned long request, int error) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_ioctlErrors[request] = error;
}

void FakeV4L2::failOpen(int error) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_openError = error;
}

void FakeV4L2::failMmap(int error) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_mmapError = error;
}

void FakeV4L2::stallFrames() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stalled = true;
}

void FakeV4L2::limitBuffers(uint32_t count) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_maxBuffers = count;
}

int FakeV4L2::openDescriptors() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<int>(m_descriptors.size());
}

int FakeV4L2::activeMappings() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<int>(m_mappings.size());
}

int FakeV4L2::requestCount(unsigned long request) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_requestCounts.find(request);
    return it == m_requestCounts.end() ? 0 : it->second;
}

std::vector<std::string> FakeV4L2::listVideoNodes() {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::string> nodes;
    for (const auto& device : m_devices)
        nodes.push_back(device->camera.path);
    return nodes;
}

int FakeV4L2::open(const char* path, int) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_openError != 0) return fail(m_openError);
    for (auto& device : m_devices) {
        if (device->camera.path == path) {
            m_descriptors[m_nextFd] = device.get();
            return m_nextFd++;
        }
    }
    return fail(ENOENT);
}

int FakeV4L2::close(int fd) {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_descriptors.erase(fd) == 1 ? 0 : fail(EBADF);
}

FakeV4L2::Device* FakeV4L2::deviceFor(int fd) {
    const auto it = m_descriptors.find(fd);
    return it == m_descriptors.end() ? nullptr : it->second;
}

int FakeV4L2::ioctl(int fd, unsigned long request, void* arg) {
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_requestCounts[request];

    Device* device = deviceFor(fd);
    if (!device) return fail(EBADF);

    const auto error = m_ioctlErrors.find(request);
    if (error != m_ioctlErrors.end()) return fail(error->second);

    const int result = handle(*device, request, arg);
    m_changed.notify_all();
    return result;
}

int FakeV4L2::handle(Device& device, unsigned long request, void* arg) {
    const FakeCamera& camera = device.camera;

    switch (request) {
    case VIDIOC_QUERYCAP: {
        auto& caps = *static_cast<v4l2_capability*>(arg);
        caps = {};
        std::strncpy(reinterpret_cast<char*>(caps.card), camera.card.c_str(), sizeof(caps.card) - 1);
        caps.capabilities = camera.capabilities;
        return 0;
    }
    case VIDIOC_ENUM_FMT: {
        auto& desc = *static_cast<v4l2_fmtdesc*>(arg);
        if (desc.index >= camera.formats.size()) return fail(EINVAL);
        desc.pixelformat = camera.formats[desc.index].fourcc;
        return 0;
    }
    case VIDIOC_ENUM_FRAMESIZES: {
        auto& size = *static_cast<v4l2_frmsizeenum*>(arg);
        const auto format = std::find_if(camera.formats.begin(), camera.formats.end(),
                                         [&](const FakeFormat& f) { return f.fourcc == size.pixel_format; });
        if (format == camera.formats.end()) return fail(EINVAL);
        if (format->sizes.empty()) {
            if (size.index > 0) return fail(EINVAL);
            size.type = V4L2_FRMSIZE_TYPE_STEPWISE;
            size.stepwise = { 160, 1920, 2, 120, 1080, 2 };
            return 0;
        }
        if (size.index >= format->sizes.size()) return fail(EINVAL);
        size.type = V4L2_FRMSIZE_TYPE_DISCRETE;
        size.discrete = { format->sizes[size.index].first, format->sizes[size.index].second };
        return 0;
    }
    case VIDIOC_G_FMT:
        static_cast<v4l2_format*>(arg)->fmt.pix = device.format;
        return 0;
    case VIDIOC_S_FMT: {
        // Like a real driver: keep whatever is not supported at its current value.
        auto& wanted = static_cast<v4l2_format*>(arg)->fmt.pix;
        for (const auto& format : camera.formats) {
            if (format.fourcc != wanted.pixelformat) continue;
            device.format.pixelformat = format.fourcc;
            const bool sizeSupported = format.sizes.empty() ||
                std::find(format.sizes.begin(), format.sizes.end(), std::make_pair(wanted.width, wanted.height)) != format.sizes.end();
            if (sizeSupported) {
                device.format.width = wanted.width;
                device.format.height = wanted.height;
            }
        }
        updateLayout(device.format);
        wanted = device.format;
        return 0;
    }
    case VIDIOC_REQBUFS: {
        auto& req = *static_cast<v4l2_requestbuffers*>(arg);
        req.count = std::min(req.count, m_maxBuffers);
        device.queue.clear();
        device.buffers.assign(req.count, std::vector<uint8_t>(device.format.sizeimage));
        return 0;
    }
    case VIDIOC_QUERYBUF: {
        auto& buf = *static_cast<v4l2_buffer*>(arg);
        if (buf.index >= device.buffers.size()) return fail(EINVAL);
        buf.length = device.format.sizeimage;
        buf.m.offset = buf.index * device.format.sizeimage;
        return 0;
    }
    case VIDIOC_QBUF: {
        const auto& buf = *static_cast<v4l2_buffer*>(arg);
        const bool alreadyQueued = std::find(device.queue.begin(), device.queue.end(), buf.index) != device.queue.end();
        if (buf.index >= device.buffers.size() || alreadyQueued) return fail(EINVAL);
        device.queue.push_back(buf.index);
        return 0;
    }
    case VIDIOC_DQBUF: {
        auto& buf = *static_cast<v4l2_buffer*>(arg);
        if (!device.streaming) return fail(EINVAL);
        if (device.queue.empty()) return fail(EAGAIN);
        buf.index = device.queue.front();
        device.queue.pop_front();
        fillFrame(device.buffers[buf.index], device.format, camera);
        buf.bytesused = device.format.sizeimage;
        return 0;
    }
    case VIDIOC_STREAMON:
        device.streaming = true;
        return 0;
    case VIDIOC_STREAMOFF:
        device.streaming = false;
        device.queue.clear();
        return 0;
    default:
        return fail(ENOTTY);
    }
}

void* FakeV4L2::mmap(size_t length, int, int, int fd, off_t offset) {
    std::lock_guard<std::mutex> lock(m_mutex);
    Device* device = deviceFor(fd);
    const size_t index = length > 0 ? static_cast<size_t>(offset) / length : 0;
    if (m_mmapError != 0 || !device || index >= device->buffers.size()) {
        errno = m_mmapError != 0 ? m_mmapError : EINVAL;
        return MAP_FAILED;
    }
    void* address = device->buffers[index].data();
    m_mappings.insert(address);
    return address;
}

int FakeV4L2::munmap(void* addr, size_t) {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_mappings.erase(addr) == 1 ? 0 : fail(EINVAL);
}

int FakeV4L2::poll(pollfd* fds, nfds_t count, int timeoutMs) {
    std::unique_lock<std::mutex> lock(m_mutex);
    const auto frameReady = [&] {
        Device* device = count > 0 ? deviceFor(fds[0].fd) : nullptr;
        return device && device->streaming && !m_stalled && !device->queue.empty();
    };
    if (!m_changed.wait_for(lock, std::chrono::milliseconds(timeoutMs), frameReady)) return 0;
    lock.unlock();

    std::this_thread::sleep_for(kFrameInterval);
    fds[0].revents = POLLIN;
    return 1;
}

} // namespace ccap_test
