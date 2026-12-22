#include "usb_midi_in.h"
#include <algorithm>

namespace usb_midi {
namespace {
// USB MIDI 1.0, table 4-1: code index numbers, cable 0.
constexpr uint8_t kCinTwoByteCommon = 0x2;
constexpr uint8_t kCinThreeByteCommon = 0x3;
constexpr uint8_t kCinSysexContinues = 0x4;
constexpr uint8_t kCinOneByte = 0x5; ///< Single-byte system common, or sysex ending with one byte
constexpr uint8_t kCinSysexEndsTwo = 0x6;
constexpr uint8_t kCinSysexEndsThree = 0x7;
constexpr uint8_t kCinRealTime = 0xF;
constexpr uint8_t kClock = 0xF8;
constexpr uint8_t kLift = 64;    ///< The engine's default note-off velocity (kDefaultLiftValue)
constexpr uint8_t kSustain = 64; ///< CC 64, the sustain pedal
} // namespace

void InStream::push(uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3) {
	if (count_ == kCapacity) {
		dropped_++;
		return;
	}
	ring_[(head_ + count_) % kCapacity] = {cin, b1, b2, b3};
	count_++;
}

void InStream::track(surface::MidiMessage message) {
	uint8_t const type = message.status & 0xF0;
	auto& notes = held_[message.status & 0x0F];
	if (type == 0x90 && message.data2 > 0) {
		notes.set(message.data1 & 0x7F);
	}
	else if (type == 0x80 || type == 0x90) {
		notes.reset(message.data1 & 0x7F);
	}
	else if (type == 0xB0 && message.data1 == kSustain) {
		sustain_.set(message.status & 0x0F, message.data2 >= 64);
	}
	else if (type == 0xB0 && (message.data1 == 123 || message.data1 == 120)) { // all notes off, all sound off
		notes.reset();
	}
}

void InStream::Packets::message(surface::MidiMessage message) {
	stream_.track(message);
	stream_.push(message.status >> 4, message.status, message.data1, message.data2);
}

void InStream::Packets::sysex(std::span<uint8_t const> message) {
	while (message.size() > 3) {
		stream_.push(kCinSysexContinues, message[0], message[1], message[2]);
		message = message.subspan(3);
	}
	switch (message.size()) {
	case 1:
		stream_.push(kCinOneByte, message[0], 0, 0);
		break;
	case 2:
		stream_.push(kCinSysexEndsTwo, message[0], message[1], 0);
		break;
	case 3:
		stream_.push(kCinSysexEndsThree, message[0], message[1], message[2]);
		break;
	default:
		break;
	}
}

void InStream::Packets::realTime(uint8_t byte) {
	stream_.push(kCinRealTime, byte, 0, 0);
}

void InStream::Packets::systemCommon(uint8_t status, uint8_t data1, uint8_t data2) {
	switch (status) {
	case 0xF2: // song position pointer
		stream_.push(kCinThreeByteCommon, status, data1, data2);
		break;
	case 0xF1: // MTC quarter frame, song select
	case 0xF3:
		stream_.push(kCinTwoByteCommon, status, data1, 0);
		break;
	default: // tune request
		stream_.push(kCinOneByte, status, 0, 0);
		break;
	}
}

void InStream::feed(std::span<uint8_t const> bytes) {
	parser_.feed(bytes, packets_);
}

size_t InStream::take(std::span<uint8_t> into) {
	size_t taken = 0;
	while (count_ > 0 && taken + 4 <= into.size()) {
		Packet const& packet = ring_[head_];
		std::copy(packet.begin(), packet.end(), into.begin() + long(taken));
		taken += 4;
		head_ = (head_ + 1) % kCapacity;
		count_--;
		if (packet[0] == kCinRealTime && packet[1] == kClock) {
			break; // the engine stamps a delivery with one time: one clock each
		}
	}
	return taken;
}

void InStream::releaseHeld() {
	for (uint8_t channel = 0; channel < 16; channel++) {
		for (uint8_t note = 0; note < 128; note++) {
			if (held_[channel].test(note)) {
				push(0x8, uint8_t(0x80 | channel), note, kLift);
			}
		}
		held_[channel].reset();
	}
	for (uint8_t channel = 0; channel < 16; channel++) {
		if (sustain_.test(channel)) {
			push(0xB, uint8_t(0xB0 | channel), kSustain, 0);
		}
	}
	sustain_.reset();
}

void InStream::reset() {
	parser_ = surface::MidiInParser{};
	head_ = count_ = 0;
	for (auto& channel : held_) {
		channel.reset();
	}
	sustain_.reset();
}

} // namespace usb_midi
