// A raw MIDI port, as ALSA's rawmidi has it in non-blocking mode: bytes in and bytes out, neither ever waiting. The
// surface runner talks to the Push 2's User Port through it (push2_rawmidi.h opens the real one); the tests give one of
// their own.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace surface {

class MidiPort {
public:
	virtual ~MidiPort() = default;
	/// Takes bytes that have arrived, at most into.size(): how many, 0 if none have. Never waits.
	virtual size_t read(std::span<uint8_t> into) = 0;
	/// Offers bytes to send: how many the port took, which may be fewer than offered, or 0, when its buffer is full.
	/// Never waits.
	virtual size_t write(std::span<uint8_t const> bytes) = 0;
	/// Whether everything written has left the port's output buffer for the driver. Never waits. (What the driver still
	/// has in flight is the port's to wait for when it closes.)
	virtual bool outputEmpty() = 0;
};

} // namespace surface
