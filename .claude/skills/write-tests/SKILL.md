---
name: write-tests
description: Write or change GoogleTest tests in this repository, including camera tests with the fake V4L2 device. Use for every behaviour change and when coverage is too low.
---

# Writing tests

Tests use GoogleTest and GoogleMock and live in `tests/`. Add to an existing file when the topic fits. A new
file must also be added to `tests/CMakeLists.txt`.

| Code under test | Test file |
|---|---|
| `src/ccap_imp_linux.cpp`, `src/ccap_imp.cpp` | `test_v4l2_provider.cpp` |
| `src/ccap_convert*.cpp` | `test_color_conversions.cpp`, `test_yuv_conversions.cpp`, `test_frame_conversions.cpp` |
| `cli/` | `test_ccap_cli.cpp`, which runs the CLI with the fake camera |

## The fake camera

`FakeV4L2` behaves like a camera driver in memory. `test_v4l2_provider.cpp` has a fixture around it:

```cpp
TEST_F(V4L2ProviderTest, Start_LeavesNoMappingsWhenMmapFails) {
    io->failMmap(ENOMEM); // make one driver call fail
    ASSERT_TRUE(provider->open(""));

    EXPECT_FALSE(provider->start());
    EXPECT_EQ(io->activeMappings(), 0); // nothing leaked
}
```

- Other failures: `failOpen`, `failIoctl`, `stallFrames`, `limitBuffers`.
- Other cameras: pass a `FakeCamera` with your own formats and sizes to `useCamera`.

## What a good test looks like

- Name: `What_ExpectedResult`, for example `Open_FailsForUnknownDevice`.
- It checks behaviour visible from outside, not private details.
- It fails when you undo your change. Try it.
- It does not depend on time. Wait for an event with a generous limit instead of sleeping.
- A callback that writes to a local variable must be stopped before the test ends (`provider->stop()`).
- Cover the error paths too. In camera code that is where the bugs are.
