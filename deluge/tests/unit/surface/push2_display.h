// The Push 2 display's wire format, as Ableton documents it ("Push 2 MIDI and Display Interface Manual", Display
// Interface Protocol) and spike 01's push2_display_test.py sends it: for each frame, the 16-byte frame header, then the
// frame's 327,680 bytes (160 lines of 2048, mask already applied: push2_frame.h) in 16 KB bulk transfers on the
// display's endpoint. Nothing else is ever sent to the display interface: other headers and sizes are reserved and can
// make the Push 2 unusable. Pure, no I/O: the USB writes are push2_usb.cpp's.
#pragma once
#include "push2_frame.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace surface {

/// The documented frame header.
constexpr std::array<uint8_t, 16> kDisplayFrameHeader{0xFF, 0xCC, 0xAA, 0x88, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
constexpr size_t kDisplayChunkBytes = 16384; ///< The host-side buffer size the doc suggests

constexpr size_t kDisplayTransfers = 1 + kDisplayFrameBytes / kDisplayChunkBytes; ///< The header and 20 chunks

/// The bulk transfers that send one display frame (DisplayFrame::bytes(), mask applied), in order: the frame header,
/// then the frame in 20 chunks of 16 KB, sent as given (the mask is not applied again). Only a whole frame can be given.
/// The spans point into kDisplayFrameHeader and frame.
std::array<std::span<uint8_t const>, kDisplayTransfers>
displayTransfers(std::span<uint8_t const, kDisplayFrameBytes> frame);

/// Whether a transfer is one the display may be sent: the exact frame header, or a 16 KB chunk of pixel data. A sink on
/// the device refuses anything else, as a last guard against reserved messages.
bool isDisplayTransfer(std::span<uint8_t const> transfer);

/// Where display transfers go: the display's bulk endpoint on the device (push2_usb.cpp), a recording in the tests.
class DisplaySink {
public:
	virtual ~DisplaySink() = default;
	/// Sends one transfer; true only if all of it went.
	virtual bool write(std::span<uint8_t const> transfer) = 0;
};

/// The Push screen's work without its thread or clock (push_screen.h): draws OLED images on its one frame and sends it
/// to a sink, one whole frame at a time (displayTransfers()), at the times it's told. Used from one thread (the Push
/// screen's), never the firmware's real-time one: a write can take as long as the USB transfer.
class DisplayWriter {
public:
	/// repeatSeconds: how long after the last frame went it is sent again with no new one (kKeepAliveSeconds unless
	/// a run asks for a steady refresh rate).
	explicit DisplayWriter(DisplaySink& sink, double repeatSeconds = kKeepAliveSeconds);

	/// A new OLED image, at this time in seconds: its frame is drawn and sent.
	void show(OledImage oledImage, double now);
	/// A whole new picture (DisplayFrame::draw()), at this time in seconds: drawn and sent.
	void show(std::span<uint16_t const, size_t(kDisplayWidth) * kDisplayHeight> rgb565, double now);

	/// At this time in seconds: sends the last frame again if none has gone for repeatSeconds (kKeepAliveSeconds by
	/// default), or kRetrySeconds after a failed one, since the Push 2 turns its display black when no frame arrives
	/// within 2 seconds.
	void tick(double now);

	/// When tick() next sends something, in seconds: none before the first frame.
	std::optional<double> nextDue() const;

	static constexpr double kKeepAliveSeconds = 1.0;
	/// After a frame failed part way, how soon the last frame is tried again (or the repeat interval, if shorter).
	static constexpr double kRetrySeconds = 0.25;

	/// Frames sent whole, and frames whose sending failed part way, since the writer was made.
	struct Counts {
		uint64_t sent;
		uint64_t failed;
	};
	Counts counts() const;

private:
	/// Sends frame_ whole, or up to the transfer that failed.
	void send(double now);

	DisplaySink& sink_;
	double repeatSeconds_;
	DisplayFrame frame_;      ///< The latest image's
	bool shown_ = false;      ///< Whether there has been an image
	double lastTriedAt_ = 0;  ///< When frame_ was last sent, or its sending failed
	bool lastFailed_ = false; ///< Whether that sending failed
	Counts counts_{};
};

} // namespace surface
