#pragma once
// src/host/rumble.h — forwarding header (stage A0 of the shared engine, docs/input.md "Vibration"): the gamepad's vibration
// motors and a DualSense's output report (M21: rac1-native-game's #10, carried over as it was) live in the engine now,
// engine/src/rac/pad/ (rac::pad: rumble.{h,cpp}, dualsense.{h,cpp}; its docs/DESIGN.md section 8), the same code apart
// from names. RAC3 keeps its name through the alias below (rac3::rumble, used by src/host/host_pad.cpp), and the testing
// variable keeps its: RAC3_DUALSENSE_OUT (the engine's RAC_ENV("DUALSENSE_OUT") with RAC3's prefix). A later clean-up can
// point host_pad.cpp at <rac/pad/rumble.h> and drop this header.
#include <rac/pad/rumble.h>

namespace rac3 {
namespace rumble = ::rac::rumble;
}  // namespace rac3
