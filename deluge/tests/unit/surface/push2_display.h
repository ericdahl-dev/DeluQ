// The Push 2 display's wire format, as Ableton documents it ("Push 2 MIDI and Display Interface Manual", Display
// Interface Protocol) and spike 01's push2_display_test.py sends it: for each frame, the 16-byte frame header, then the
// frame's 327,680 bytes (160 lines of 2048, mask already applied by displayFrame()) in 16 KB bulk transfers on the
// display's endpoint. Nothing else is ever sent to the display interface: other headers and sizes are reserved and can
// make the Push 2 unusable. Pure, no I/O: the USB writes are push2_usb.cpp's.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace surface {

/// The documented frame header.
constexpr std::array<uint8_t, 16> kDisplayFrameHeader{0xFF, 0xCC, 0xAA, 0x88, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
constexpr size_t kDisplayFrameBytes = 160 * 2048; ///< 160 lines of 1920 pixel bytes and 128 filler bytes
constexpr size_t kDisplayChunkBytes = 16384;      ///< The host-side buffer size the doc suggests

/// The bulk transfers that send one display frame (displayFrame()'s 160 lines, mask applied), in order: the frame
/// header, then the frame in 20 chunks of 16 KB, sent as given (the mask is not applied again). None if the frame is
/// not exactly kDisplayFrameBytes: a partial frame is never sent. The spans point into kDisplayFrameHeader and frame.
std::vector<std::span<uint8_t const>> displayTransfers(std::span<uint8_t const> frame);

} // namespace surface
