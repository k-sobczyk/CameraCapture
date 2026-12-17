/**
 * @file fake_v4l2_autoinstall.cpp
 * @brief Linked into test binaries that must see the fake camera without any setup code.
 *
 * Used by ccap-cli-fake: the normal CLI sources, running against a fake camera.
 */

#include "fake_v4l2.h"

namespace {

[[maybe_unused]] const bool s_installed = [] {
    ccap::setV4L2Io(std::make_shared<ccap_test::FakeV4L2>(ccap_test::FakeCamera{}));
    return true;
}();

} // namespace
