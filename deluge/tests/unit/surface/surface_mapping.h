// Which Push 2 control is which Deluge control: every choice the surface adapter makes, in one place.
#pragma once

#include <cstdint>

namespace surface::mapping {

/// Push 2 pads: notes 36 (bottom left) to 99 (top right), rows of 8 upward.
constexpr uint8_t kFirstPadNote = 36;
constexpr int kPadColumns = 8;

} // namespace surface::mapping
