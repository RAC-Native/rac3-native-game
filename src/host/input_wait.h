#pragma once
// The loop's wait for the display, before it reads the pad (V-Sync on: the picture of what was pressed is then the next one in the
// swapchain's queue, not behind the ones that fill it). The engine's rac/platform/frame_wait.h, its docs/input-delay.md.
// RAC3_FRAME_QUEUE=0: no wait; RAC3_LATENCY=1: the delay measured, a line every 10 s.
#include <rac/vk/frame_wait_display.h>

namespace rac3::host {
using InputWait = rac::platform::FrameWait<rac::vk::FrameWaitDisplay>;
}
