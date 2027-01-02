// A raw MIDI port, as ALSA's rawmidi has it in non-blocking mode: bytes in and bytes out, neither ever waiting; only
// wait() does, for bytes to come. The surface runner talks to the Push 2's User Port through it (push2_rawmidi.h opens
// the real one); the tests give one of their own.
#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <thread>

namespace surface {

class MidiPort {
public:
	virtual ~MidiPort() = default;
	/// Takes bytes that have arrived, at most into.size(): how many, 0 if none have. Never waits.
	virtual size_t read(std::span<uint8_t> into) = 0;
	/// A file that poll() finds readable (or failed) when read() has something to give or to find out, so that one call
	/// can ask many ports; or -1: read() is the only way to know now. Never waits.
	virtual int inputFile() const { return -1; }
	/// Waits until bytes have arrived, at most this long: whether to read now. It never returns at once with nothing to
	/// read, whatever has become of the port, so a loop around it can't spin. This one, for a port that can't tell when bytes
	/// come, waits the whole time.
	virtual bool wait(std::chrono::nanoseconds atMost) {
		std::this_thread::sleep_for(atMost);
		return false;
	}
	/// Offers bytes to send: how many the port took, which may be fewer than offered, or 0, when its buffer is full.
	/// Never waits.
	virtual size_t write(std::span<uint8_t const> bytes) = 0;
	/// Whether everything written has left the port's output buffer for the driver. Never waits. (What the driver still
	/// has in flight is the port's to wait for when it closes.)
	virtual bool outputEmpty() = 0;
	/// Whether the port has stopped working for good (the Push 2 unplugged or switched off: ALSA's read or write gave
	/// an error that isn't "nothing now"). The surface runner then closes it and looks for the Push 2 again. Never
	/// waits.
	virtual bool gone() { return false; }
	/// Why it has gone, if it says (for the log), or empty. Asked once it has gone, on whichever thread closes it.
	virtual std::string whyGone() const { return {}; }
};

} // namespace surface
