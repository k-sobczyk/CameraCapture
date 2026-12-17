/**
 * @file ccap_v4l2_io.h
 * @brief Thin seam around the system calls used by the Linux V4L2 backend.
 *
 * ProviderV4L2 talks to the kernel only through V4L2Io. Production code uses the
 * real system calls; tests install a fake camera (see tests/fake_v4l2.h), so no
 * hardware is ever touched.
 *
 * Every method follows the convention of the call it wraps: failure is reported
 * through the return value and errno.
 */

#pragma once
#ifndef CCAP_V4L2_IO_H
#define CCAP_V4L2_IO_H

#if defined(__linux__) || defined(__linux) || defined(linux) || defined(__gnu_linux__)

#include <cstddef>
#include <memory>
#include <poll.h>
#include <string>
#include <sys/types.h>
#include <vector>

namespace ccap {

class V4L2Io {
public:
    virtual ~V4L2Io() = default;

    /// Paths of all /dev/video* nodes, in no particular order.
    virtual std::vector<std::string> listVideoNodes() = 0;

    virtual int open(const char* path, int flags) = 0;
    virtual int close(int fd) = 0;
    virtual int ioctl(int fd, unsigned long request, void* arg) = 0;
    virtual void* mmap(size_t length, int prot, int flags, int fd, off_t offset) = 0;
    virtual int munmap(void* addr, size_t length) = 0;
    virtual int poll(pollfd* fds, nfds_t count, int timeoutMs) = 0;
};

/// The implementation picked up by newly created providers. Defaults to the real system calls.
std::shared_ptr<V4L2Io> getV4L2Io();

/// Replace the implementation used by providers created from now on. Intended for tests only.
/// Pass nullptr to restore the real system calls.
void setV4L2Io(std::shared_ptr<V4L2Io> io);

} // namespace ccap

#endif // Linux check
#endif // CCAP_V4L2_IO_H
