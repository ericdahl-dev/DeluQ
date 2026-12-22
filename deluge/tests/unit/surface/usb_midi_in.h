// USB MIDI in (Dex v6gzc943): one USB MIDI port's input as the engine's USB host port reads it. Raw bytes from the
// port (a Midihub's, read by the MIDI writer, usb_midi_out.h) are parsed with the surface's MIDI parser (midi_in.h) and
// turned into USB-MIDI event packets (USB MIDI 1.0, 4 bytes each), which the host's USB stack stand-in
// (host_usb_midi.h) hands to the engine as a hosted device's received data. Pure: no thread, no port, no engine. Used
// from one thread, the firmware's.
//
// It remembers which notes the port holds (note on, not yet off) and whether its sustain pedal is down, so that when
// the port goes the engine can be given their release (releaseHeld()) before the port is detached: on a Deluge a
// key held while its USB device is unplugged stays held.
#pragma once
#include "midi_in.h"
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <span>

namespace usb_midi {

class InStream {
public:
	/// Packets waiting, at most. Each byte fed makes at most one packet, but for a sysex's, which all come out at its F7;
	/// releaseHeld() may add one per note and channel.
	static constexpr size_t kCapacity = 4096;
	/// Kept free for releaseHeld(): every note on every channel, and each channel's pedal.
	static constexpr size_t kReleaseRoom = 16 * 128 + 16;
	/// Kept free for the sysex the parser holds when room() is counted: the longest it keeps, 3 bytes a packet.
	static constexpr size_t kSysexRoom = (surface::MidiInParser::kMaxSysex + 2) / 3;

	/// The next bytes read from the port, in order. At most room() of them.
	void feed(std::span<uint8_t const> bytes);
	/// How many bytes feed() may take now: fed no more, nothing is dropped, releaseHeld() included.
	size_t room() const {
		size_t const kept = kReleaseRoom + kSysexRoom + count_;
		return kept < kCapacity ? kCapacity - kept : 0;
	}
	/// Waiting packets, whole, into into (at most into.size() / 4): how many bytes. A batch ends after a clock (F8), so
	/// no two clocks reach the engine in one delivery, which it stamps with one time.
	size_t take(std::span<uint8_t> into);
	/// Whether no packet waits.
	bool empty() const { return count_ == 0; }
	/// The port has gone: a note off (velocity 64, the engine's default lift) for each note it holds, then the pedal
	/// up on each channel where it was down. Each once: they are forgotten.
	void releaseHeld();
	/// Whether the port holds this note on this channel (0-15).
	bool held(uint8_t channel, uint8_t note) const { return held_[channel & 0x0F].test(note & 0x7F); }
	/// A new connection: nothing waits, nothing is held, and the parser starts afresh. dropped() counts on.
	void reset();
	/// Packets dropped for want of room (none, if feed() is given at most room()).
	uint64_t dropped() const { return dropped_; }

private:
	using Packet = std::array<uint8_t, 4>;
	class Packets : public surface::MidiInSink {
	public:
		explicit Packets(InStream& stream) : stream_(stream) {}
		void message(surface::MidiMessage message) override;
		void sysex(std::span<uint8_t const> message) override;
		void realTime(uint8_t byte) override;
		void systemCommon(uint8_t status, uint8_t data1, uint8_t data2) override;

	private:
		InStream& stream_;
	};

	void push(uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3);
	void track(surface::MidiMessage message);

	surface::MidiInParser parser_;
	Packets packets_{*this};
	std::array<Packet, kCapacity> ring_{};
	size_t head_ = 0;
	size_t count_ = 0;
	std::array<std::bitset<128>, 16> held_{};
	std::bitset<16> sustain_{};
	uint64_t dropped_ = 0;
};

} // namespace usb_midi
