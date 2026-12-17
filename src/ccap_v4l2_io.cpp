/**
 * @file ccap_v4l2_io.cpp
 * @brief Real system call implementation of V4L2Io.
 */

#if defined(__linux__) || defined(__linux) || defined(linux) || defined(__gnu_linux__)

#include "ccap_v4l2_io.h"

#include <fcntl.h>
#include <filesystem>
#include <mutex>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <utility>

namespace ccap {

namespace {

class SystemV4L2Io final : public V4L2Io {
public:
    std::vector<std::string> listVideoNodes() override {
        std::vector<std::string> nodes;
        for (const auto& entry : std::filesystem::directory_iterator("/dev")) {
            if (entry.path().filename().string().rfind("video", 0) == 0) {
                nodes.push_back(entry.path().string());
            }
        }
        return nodes;
    }

    int open(const char* path, int flags) override { return ::open(path, flags); }
    int close(int fd) override { return ::close(fd); }
    int ioctl(int fd, unsigned long request, void* arg) override { return ::ioctl(fd, request, arg); }

    void* mmap(size_t length, int prot, int flags, int fd, off_t offset) override {
        return ::mmap(nullptr, length, prot, flags, fd, offset);
    }

    int munmap(void* addr, size_t length) override { return ::munmap(addr, length); }
    int poll(pollfd* fds, nfds_t count, int timeoutMs) override { return ::poll(fds, count, timeoutMs); }
};

struct IoHolder {
    std::mutex mutex;
    std::shared_ptr<V4L2Io> io = std::make_shared<SystemV4L2Io>();
};

IoHolder& ioHolder() {
    static IoHolder holder;
    return holder;
}

} // namespace

std::shared_ptr<V4L2Io> getV4L2Io() {
    auto& holder = ioHolder();
    std::lock_guard<std::mutex> lock(holder.mutex);
    return holder.io;
}

void setV4L2Io(std::shared_ptr<V4L2Io> io) {
    auto& holder = ioHolder();
    std::lock_guard<std::mutex> lock(holder.mutex);
    holder.io = io ? std::move(io) : std::make_shared<SystemV4L2Io>();
}

} // namespace ccap

#endif // Linux check
