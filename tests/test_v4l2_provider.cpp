/**
 * @file test_v4l2_provider.cpp
 * @brief Unit tests for the Linux V4L2 backend, running against a fake camera.
 */

#include "ccap_imp_linux.h"
#include "fake_v4l2.h"

#include <atomic>
#include <cerrno>
#include <fcntl.h>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <memory>
#include <mutex>
#include <sys/mman.h>
#include <vector>

using namespace ccap;
using namespace ccap_test;
using ::testing::Contains;
using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::StartsWith;
using ::testing::UnorderedElementsAre;

namespace {

constexpr uint32_t kGrabTimeoutMs = 5000; ///< Upper bound only: the fake delivers frames within milliseconds.

class V4L2ProviderTest : public ::testing::Test {
protected:
    void SetUp() override {
        setErrorCallback([this](ErrorCode code, std::string_view) {
            std::lock_guard<std::mutex> lock(m_errorMutex);
            m_errors.push_back(code);
        });
    }

    void TearDown() override {
        provider.reset();
        setErrorCallback(nullptr);
        EXPECT_EQ(io->openDescriptors(), 0) << "File descriptor leaked";
    }

    void useCamera(FakeCamera camera) {
        provider.reset();
        io = std::make_shared<FakeV4L2>(std::move(camera));
        provider = std::make_unique<ProviderV4L2>(io);
    }

    void openAndStart() {
        ASSERT_TRUE(provider->open(""));
        ASSERT_TRUE(provider->start());
    }

    std::vector<ErrorCode> errors() {
        std::lock_guard<std::mutex> lock(m_errorMutex);
        return m_errors;
    }

    std::shared_ptr<FakeV4L2> io = std::make_shared<FakeV4L2>(FakeCamera{});
    std::unique_ptr<ProviderV4L2> provider = std::make_unique<ProviderV4L2>(io);

private:
    std::mutex m_errorMutex;
    std::vector<ErrorCode> m_errors;
};

FakeCamera cameraWithFormat(uint32_t fourcc) {
    FakeCamera camera;
    camera.formats = { { fourcc, { { 640, 480 } } } };
    return camera;
}

// ---------------------------------------------------------------- discovery

TEST_F(V4L2ProviderTest, FindDeviceNames_ListsOnlyCaptureDevices) {
    FakeCamera encoder;
    encoder.path = "/dev/video1";
    encoder.card = "Encoder";
    encoder.capabilities = V4L2_CAP_VIDEO_OUTPUT;
    io->addCamera(encoder);

    EXPECT_THAT(provider->findDeviceNames(), ElementsAre("Fake Camera"));
}

TEST_F(V4L2ProviderTest, FindDeviceNames_UsesPathWhenDeviceHasNoName) {
    FakeCamera camera;
    camera.card = "";
    useCamera(camera);

    EXPECT_THAT(provider->findDeviceNames(), ElementsAre("/dev/video0"));
}

TEST_F(V4L2ProviderTest, FindDeviceNames_SkipsInaccessibleDevices) {
    io->failOpen(EACCES);
    EXPECT_THAT(provider->findDeviceNames(), IsEmpty());
}

// --------------------------------------------------------------------- open

TEST_F(V4L2ProviderTest, Open_WithoutNamePicksLowestNode) {
    FakeCamera second;
    second.path = "/dev/video2";
    second.card = "Second";
    useCamera(second);
    io->addCamera(FakeCamera{});

    ASSERT_TRUE(provider->open(""));
    EXPECT_EQ(provider->getDeviceInfo()->deviceName, "Fake Camera");
}

TEST_F(V4L2ProviderTest, Open_FindsDeviceByNameOrPath) {
    for (const char* id : { "Fake Camera", "/dev/video0" }) {
        EXPECT_TRUE(provider->open(id)) << id;
        EXPECT_TRUE(provider->isOpened()) << id;
        provider->close();
        EXPECT_FALSE(provider->isOpened()) << id;
    }
}

TEST_F(V4L2ProviderTest, Open_FailsForUnknownDevice) {
    EXPECT_FALSE(provider->open("Missing Camera"));
    EXPECT_THAT(errors(), ElementsAre(ErrorCode::InvalidDevice));
}

TEST_F(V4L2ProviderTest, Open_FailsWhenThereIsNoCamera) {
    io = std::make_shared<FakeV4L2>();
    provider = std::make_unique<ProviderV4L2>(io);

    EXPECT_FALSE(provider->open(""));
    EXPECT_THAT(errors(), ElementsAre(ErrorCode::NoDeviceFound));
}

TEST_F(V4L2ProviderTest, Open_FailsWhenAccessIsDenied) {
    io->failOpen(EACCES);
    EXPECT_FALSE(provider->open("/dev/video0"));
    EXPECT_THAT(errors(), ElementsAre(ErrorCode::DeviceOpenFailed));
}

TEST_F(V4L2ProviderTest, Open_FailsWhenAlreadyOpened) {
    ASSERT_TRUE(provider->open(""));
    EXPECT_FALSE(provider->open(""));
    EXPECT_THAT(errors(), ElementsAre(ErrorCode::DeviceOpenFailed));
    EXPECT_TRUE(provider->isOpened());
}

TEST_F(V4L2ProviderTest, Open_RejectsUnsuitableDevicesAndClosesThem) {
    FakeCamera notACamera;
    notACamera.capabilities = V4L2_CAP_STREAMING;
    FakeCamera noStreaming;
    noStreaming.capabilities = V4L2_CAP_VIDEO_CAPTURE;

    for (const auto& camera : { notACamera, noStreaming, cameraWithFormat(V4L2_PIX_FMT_H264) }) {
        useCamera(camera);
        EXPECT_FALSE(provider->open("/dev/video0"));
        EXPECT_FALSE(provider->isOpened());
        EXPECT_EQ(io->openDescriptors(), 0);
    }
}

TEST_F(V4L2ProviderTest, Open_FailsWhenCapabilitiesCannotBeRead) {
    io->failIoctl(VIDIOC_QUERYCAP, EIO);
    EXPECT_FALSE(provider->open("/dev/video0"));
    EXPECT_THAT(errors(), Contains(ErrorCode::DeviceOpenFailed));
}

// -------------------------------------------------------------- device info

TEST_F(V4L2ProviderTest, DeviceInfo_IsEmptyUntilOpened) {
    EXPECT_FALSE(provider->getDeviceInfo().has_value());
}

TEST_F(V4L2ProviderTest, DeviceInfo_ReportsSupportedFormats) {
    FakeCamera camera;
    camera.formats = {
        { V4L2_PIX_FMT_YUYV, { { 640, 480 } } },
        { V4L2_PIX_FMT_H264, {} },  // Unknown to ccap
        { V4L2_PIX_FMT_MJPEG, {} }, // Known, but ccap has no pixel format for it
        { V4L2_PIX_FMT_NV12, { { 1280, 720 } } },
    };
    useCamera(camera);
    ASSERT_TRUE(provider->open(""));

    const auto info = provider->getDeviceInfo();
    ASSERT_TRUE(info.has_value());
    EXPECT_THAT(info->supportedPixelFormats, UnorderedElementsAre(PixelFormat::YUYV, PixelFormat::NV12));
    ASSERT_FALSE(info->supportedResolutions.empty());
    EXPECT_EQ(info->supportedResolutions.front().width, 640u);
    EXPECT_EQ(info->supportedResolutions.back().height, 720u);
}

TEST_F(V4L2ProviderTest, DeviceInfo_FormatsAreNotDuplicatedAfterReopen) {
    ASSERT_TRUE(provider->open(""));
    provider->close();
    ASSERT_TRUE(provider->open(""));
    EXPECT_THAT(provider->getDeviceInfo()->supportedPixelFormats, UnorderedElementsAre(PixelFormat::YUYV, PixelFormat::NV12));
}

// Known defect: the resolution list grows with every open(). Remove DISABLED_ together with the fix.
TEST_F(V4L2ProviderTest, DISABLED_DeviceInfo_ResolutionsAreNotDuplicatedAfterReopen) {
    ASSERT_TRUE(provider->open(""));
    const auto before = provider->getDeviceInfo()->supportedResolutions.size();
    provider->close();
    ASSERT_TRUE(provider->open(""));
    EXPECT_EQ(provider->getDeviceInfo()->supportedResolutions.size(), before);
}

TEST_F(V4L2ProviderTest, DeviceInfo_ExpandsStepwiseRangeToCommonSizes) {
    FakeCamera camera;
    camera.formats = { { V4L2_PIX_FMT_YUYV, {} } };
    useCamera(camera);
    ASSERT_TRUE(provider->open(""));

    const auto resolutions = provider->getDeviceInfo()->supportedResolutions;
    ASSERT_FALSE(resolutions.empty());
    for (const auto& size : resolutions) {
        EXPECT_LE(size.width, 1920u);
        EXPECT_LE(size.height, 1080u);
    }
}

// -------------------------------------------------------------------- start

TEST_F(V4L2ProviderTest, Start_FailsWhenNotOpened) {
    EXPECT_FALSE(provider->start());
    EXPECT_THAT(errors(), ElementsAre(ErrorCode::DeviceStartFailed));
}

TEST_F(V4L2ProviderTest, Start_IsIdempotent) {
    openAndStart();
    EXPECT_TRUE(provider->start());
    EXPECT_EQ(io->requestCount(VIDIOC_STREAMON), 1);
}

TEST_F(V4L2ProviderTest, Start_FailsWhenAnyDriverRequestFails) {
    for (unsigned long request : { VIDIOC_G_FMT, VIDIOC_REQBUFS, VIDIOC_QUERYBUF, VIDIOC_QBUF, VIDIOC_STREAMON }) {
        useCamera(FakeCamera{});
        io->failIoctl(request, EIO);
        ASSERT_TRUE(provider->open(""));
        EXPECT_FALSE(provider->start()) << "request " << request;
        EXPECT_FALSE(provider->isStarted()) << "request " << request;
    }
    EXPECT_THAT(errors(), Contains(ErrorCode::DeviceStartFailed));
}

TEST_F(V4L2ProviderTest, Start_FailsWhenDriverGrantsTooFewBuffers) {
    io->limitBuffers(1);
    ASSERT_TRUE(provider->open(""));
    EXPECT_FALSE(provider->start());
    EXPECT_THAT(errors(), Contains(ErrorCode::MemoryAllocationFailed));
}

TEST_F(V4L2ProviderTest, Start_LeavesNoMappingsWhenMmapFails) {
    io->failMmap(ENOMEM);
    ASSERT_TRUE(provider->open(""));
    EXPECT_FALSE(provider->start());
    EXPECT_THAT(errors(), Contains(ErrorCode::MemoryAllocationFailed));
    EXPECT_EQ(io->activeMappings(), 0);
}

// Known defect: start() does not unmap its buffers when STREAMON fails. Remove DISABLED_ together with the fix.
TEST_F(V4L2ProviderTest, DISABLED_Start_LeavesNoMappingsWhenStreamOnFails) {
    io->failIoctl(VIDIOC_STREAMON, EBUSY);
    ASSERT_TRUE(provider->open(""));
    EXPECT_FALSE(provider->start());
    EXPECT_EQ(io->activeMappings(), 0);
}

TEST_F(V4L2ProviderTest, Start_AppliesRequestedResolution) {
    provider->set(PropertyName::Width, 1280);
    provider->set(PropertyName::Height, 720);
    openAndStart();

    const auto frame = provider->grab(kGrabTimeoutMs);
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->width, 1280u);
    EXPECT_EQ(frame->height, 720u);
}

TEST_F(V4L2ProviderTest, Start_FallsBackWhenResolutionIsNotSupported) {
    provider->set(PropertyName::Width, 333);
    provider->set(PropertyName::Height, 222);
    openAndStart();

    EXPECT_EQ(provider->get(PropertyName::Width), 640);
    EXPECT_EQ(provider->get(PropertyName::Height), 480);
}

TEST_F(V4L2ProviderTest, Start_KeepsCurrentFormatWhenSetFormatFails) {
    io->failIoctl(VIDIOC_S_FMT, EBUSY);
    provider->set(PropertyName::Width, 1280);
    provider->set(PropertyName::Height, 720);
    openAndStart();

    EXPECT_EQ(provider->get(PropertyName::Width), 640);
}

// ------------------------------------------------------------------- frames

TEST_F(V4L2ProviderTest, Grab_ConvertsYuyvToBgr) {
    openAndStart();

    const auto frame = provider->grab(kGrabTimeoutMs);
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->pixelFormat, PixelFormat::BGR24);
    EXPECT_EQ(frame->sizeInBytes, frame->stride[0] * 480);

    // The fake camera shows solid red.
    const uint8_t* center = frame->data[0] + frame->stride[0] * 240 + 320 * 3;
    EXPECT_LT(center[0], 60) << "blue";
    EXPECT_LT(center[1], 60) << "green";
    EXPECT_GT(center[2], 200) << "red";
}

TEST_F(V4L2ProviderTest, Grab_DeliversFramesInOrder) {
    openAndStart();

    uint64_t lastIndex = 0;
    uint64_t lastTimestamp = 0;
    for (int i = 0; i < 10; ++i) {
        const auto frame = provider->grab(kGrabTimeoutMs);
        ASSERT_TRUE(frame) << "frame " << i;
        if (i > 0) {
            EXPECT_GT(frame->frameIndex, lastIndex);
            EXPECT_GT(frame->timestamp, lastTimestamp);
        }
        lastIndex = frame->frameIndex;
        lastTimestamp = frame->timestamp;
    }
}

struct PlanarCase {
    uint32_t fourcc;
    PixelFormat format;
    uint32_t chromaStride;
    bool hasThirdPlane;
};

class V4L2PlanarTest : public V4L2ProviderTest, public ::testing::WithParamInterface<PlanarCase> {};

TEST_P(V4L2PlanarTest, Grab_ExposesCameraPlanesWithoutCopy) {
    const auto param = GetParam();
    useCamera(cameraWithFormat(param.fourcc));
    provider->set(PropertyName::PixelFormatInternal, static_cast<double>(param.format));
    provider->set(PropertyName::PixelFormatOutput, static_cast<double>(param.format));
    openAndStart();

    const auto frame = provider->grab(kGrabTimeoutMs);
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->pixelFormat, param.format);
    EXPECT_EQ(frame->stride[0], 640u);
    EXPECT_EQ(frame->stride[1], param.chromaStride);
    EXPECT_EQ(frame->data[0][0], 76);
    EXPECT_EQ(frame->data[1], frame->data[0] + 640 * 480);
    EXPECT_EQ(frame->data[1][0], 84);
    EXPECT_EQ(frame->data[2] != nullptr, param.hasThirdPlane);
    if (param.hasThirdPlane) {
        EXPECT_EQ(frame->data[2][0], 255);
    }
}

INSTANTIATE_TEST_SUITE_P(Formats, V4L2PlanarTest,
                         ::testing::Values(PlanarCase{ V4L2_PIX_FMT_NV12, PixelFormat::NV12, 640, false },
                                           PlanarCase{ V4L2_PIX_FMT_YUV420, PixelFormat::I420, 320, true }),
                         [](const auto& info) { return info.param.hasThirdPlane ? "I420" : "NV12"; });

TEST_F(V4L2ProviderTest, ZeroCopyFrame_ReturnsItsBufferWhenReleased) {
    provider->set(PropertyName::PixelFormatInternal, static_cast<double>(PixelFormat::YUYV));
    provider->set(PropertyName::PixelFormatOutput, static_cast<double>(PixelFormat::YUYV));
    openAndStart();

    // With 4 buffers, 20 frames can only arrive if released buffers are queued again.
    for (int i = 0; i < 20; ++i) {
        ASSERT_TRUE(provider->grab(kGrabTimeoutMs)) << "frame " << i;
    }
}

TEST_F(V4L2ProviderTest, Callback_ReceivesFramesAndCanConsumeThem) {
    std::atomic<int> calls{ 0 };
    provider->setNewFrameCallback([&](const std::shared_ptr<VideoFrame>& frame) {
        EXPECT_EQ(frame->width, 640u);
        ++calls;
        return true; // Consumed: must not reach grab()
    });
    openAndStart();

    EXPECT_FALSE(provider->grab(100));
    provider->stop(); // The callback uses a local variable, so no call may outlive this test
    EXPECT_GT(calls.load(), 0);
    EXPECT_THAT(errors(), ElementsAre(ErrorCode::FrameCaptureTimeout));
}

// ---------------------------------------------------------- runtime failures

TEST_F(V4L2ProviderTest, Grab_TimesOutWhenCameraStalls) {
    io->stallFrames();
    openAndStart();

    EXPECT_FALSE(provider->grab(50));
    EXPECT_THAT(errors(), ElementsAre(ErrorCode::FrameCaptureTimeout));
}

TEST_F(V4L2ProviderTest, UnpluggedCamera_StopsFramesButClosesCleanly) {
    io->failIoctl(VIDIOC_DQBUF, ENODEV);
    io->failIoctl(VIDIOC_STREAMOFF, ENODEV);
    openAndStart();

    EXPECT_FALSE(provider->grab(50));
    provider->close();

    EXPECT_FALSE(provider->isOpened());
    EXPECT_THAT(errors(), Contains(ErrorCode::DeviceStopFailed));
    EXPECT_EQ(io->activeMappings(), 0);
}

TEST_F(V4L2ProviderTest, Grab_FailsWhenNotStarted) {
    EXPECT_FALSE(provider->grab(10));
    EXPECT_THAT(errors(), ElementsAre(ErrorCode::DeviceStartFailed));
}

// --------------------------------------------------------------------- stop

TEST_F(V4L2ProviderTest, Stop_ReleasesBuffersAndCanRestart) {
    openAndStart();
    ASSERT_TRUE(provider->grab(kGrabTimeoutMs));
    EXPECT_EQ(io->activeMappings(), 4);

    provider->stop();
    EXPECT_FALSE(provider->isStarted());
    EXPECT_EQ(io->activeMappings(), 0);
    provider->stop(); // A second stop does nothing

    ASSERT_TRUE(provider->start());
    EXPECT_TRUE(provider->grab(kGrabTimeoutMs));
}

TEST_F(V4L2ProviderTest, Destructor_StopsAndReleasesEverything) {
    openAndStart();
    ASSERT_TRUE(provider->grab(kGrabTimeoutMs));

    provider.reset();
    EXPECT_EQ(io->activeMappings(), 0);
    EXPECT_EQ(io->openDescriptors(), 0);
    EXPECT_THAT(errors(), IsEmpty());
}

// ------------------------------------------------------- real system calls

// No camera needed: these only check that each call reaches the system and reports errors through errno.
class SystemV4L2IoTest : public ::testing::Test {
protected:
    void SetUp() override { setV4L2Io(nullptr); }

    std::shared_ptr<V4L2Io> io() const { return getV4L2Io(); }
};

TEST_F(SystemV4L2IoTest, ListVideoNodes_ReturnsOnlyVideoDevices) {
    EXPECT_THAT(io()->listVideoNodes(), Each(StartsWith("/dev/video")));
}

TEST_F(SystemV4L2IoTest, Open_ReportsMissingDevice) {
    errno = 0;
    EXPECT_EQ(io()->open("/dev/no-such-camera", O_RDWR), -1);
    EXPECT_EQ(errno, ENOENT);
}

TEST_F(SystemV4L2IoTest, Ioctl_ReportsDeviceThatIsNotACamera) {
    const int fd = io()->open("/dev/null", O_RDWR);
    ASSERT_GE(fd, 0);

    v4l2_capability caps{};
    errno = 0;
    EXPECT_EQ(io()->ioctl(fd, VIDIOC_QUERYCAP, &caps), -1);
    EXPECT_EQ(errno, ENOTTY);

    EXPECT_EQ(io()->close(fd), 0);
    EXPECT_EQ(io()->close(fd), -1) << "The descriptor should already be closed";
}

TEST_F(SystemV4L2IoTest, MmapAndPoll_WorkOnAFileDescriptor) {
    const int fd = io()->open("/dev/zero", O_RDWR);
    ASSERT_GE(fd, 0);

    constexpr size_t kLength = 4096;
    void* memory = io()->mmap(kLength, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    ASSERT_NE(memory, MAP_FAILED);
    EXPECT_EQ(static_cast<const uint8_t*>(memory)[kLength - 1], 0);
    EXPECT_EQ(io()->munmap(memory, kLength), 0);

    pollfd request{ fd, POLLIN, 0 };
    EXPECT_EQ(io()->poll(&request, 1, 1000), 1);
    EXPECT_EQ(io()->close(fd), 0);
}

} // namespace
