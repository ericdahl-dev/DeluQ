// The front panel over the PIC link (front_panel.h): the PIC's encoding, both ways.
#include "front_panel.h"
#include "pic_protocol.h"
#include <algorithm>
#include <array>
#include <utility>

namespace front_panel {
namespace {
using pic_protocol::kNextPadOff;
using pic_protocol::kSetColourForTwoColumns;
using pic_protocol::kSetLedOff;
using pic_protocol::kSetLedOn;
using pic_protocol::messageLength;

constexpr int kLeds = kLedColumns * kLedRows;
constexpr uint8_t kSetGoldKnob0Indicators = 20; ///< + kKnobIndicatorLeds brightnesses (pic.h); 21 for knob 1

/// The PIC's byte for a button (button::fromCartesian(), hid/button.h).
uint8_t byteOf(Button b) {
	return uint8_t(9 * (b.y + 2 * kRows) + b.x);
}

/// The PIC's byte for a main-grid or sidebar pad (Pad::toChar(), hid/matrix/pad.cpp).
uint8_t byteOf(Pad p) {
	auto value = uint8_t(9 * p.y + p.x / 2);
	if (p.x % 2 == 1) {
		value += 9 * kRows;
	}
	return value;
}
} // namespace

PicFrontPanel::PicFrontPanel(PicPort& port) : port_(port), song_(port.song()) {
}

void PicFrontPanel::noticeSong() {
	if (std::exchange(song_, port_.song()) == song_) {
		return;
	}
	decltype(waiting_) kept;
	bool release = halfARelease_;
	for (auto& verb : waiting_) {
		if (auto const* byte = std::get_if<uint8_t>(&verb)) {
			if (std::exchange(release, !release && *byte == kNextPadOff)) {
				if (forgotten_[*byte]) {
					forgotten_[*byte] = false;
					kept.pop_back(); // Its kNextPadOff
					continue;
				}
			}
			else if (*byte != kNextPadOff && *byte != pic_protocol::kNoPresses) { // true for the new song too
				forgotten_[*byte] = true;
				continue;
			}
		}
		else if (std::holds_alternative<Turn>(verb)) {
			continue;
		}
		else if (auto const* call = std::get_if<InTurn>(&verb); call != nullptr && call->press) {
			continue;
		}
		kept.push_back(std::move(verb));
	}
	waiting_ = std::move(kept);
}

void PicFrontPanel::release(uint8_t byte) {
	noticeSong();
	if (forgotten_[byte]) {
		forgotten_[byte] = false;
		return;
	}
	waiting_.emplace_back(kNextPadOff);
	waiting_.emplace_back(byte);
}

void PicFrontPanel::press(Button button) {
	noticeSong();
	forgotten_[byteOf(button)] = false;
	waiting_.emplace_back(byteOf(button));
}

void PicFrontPanel::release(Button button) {
	release(byteOf(button));
}

void PicFrontPanel::press(Pad pad) {
	noticeSong();
	forgotten_[byteOf(pad)] = false;
	waiting_.emplace_back(byteOf(pad));
}

void PicFrontPanel::release(Pad pad) {
	release(byteOf(pad));
}
void PicFrontPanel::nothingHeld() {
	waiting_.emplace_back(pic_protocol::kNoPresses);
}

void PicFrontPanel::turn(Encoder encoder, int detents) {
	noticeSong();
	waiting_.emplace_back(Turn{encoder, detents});
}

void PicFrontPanel::command(command_path::Command const& command) {
	noticeSong();
	waiting_.emplace_back(Asked{command, song_});
}

void PicFrontPanel::inTurn(std::function<void()> then, bool press) {
	noticeSong();
	waiting_.emplace_back(InTurn{std::move(then), press});
}

Changes PicFrontPanel::pump() {
	std::array<uint8_t, 256> fromFirmware{};
	Changes changes = exchange(fromFirmware);
	if (port_.takeFrame(mirror_.oled)) {
		changes.oled = true;
	}
	return changes;
}

Changes PicFrontPanel::exchange(std::span<uint8_t> fromFirmware) {
	Changes changes;
	std::vector<uint8_t> bytes;
	noticeSong();
	bool full = false; // Whether the firmware's buffer had no room for all that was offered
	for (;;) {
		// Nothing goes while a command that holds what follows hasn't been done
		bool const held = full || port_.commandHolds();
		// The bytes at the front of the queue, up to the first verb that is none
		bytes.clear();
		for (auto it = waiting_.begin(); !held && it != waiting_.end() && std::holds_alternative<uint8_t>(*it); ++it) {
			bytes.push_back(std::get<uint8_t>(*it));
		}
		auto const moved = port_.exchange(bytes, fromFirmware);
		picBytesLost_ += moved.lost;
		for (size_t i = 0; i < moved.queued; i++) {
			halfARelease_ = !halfARelease_ && bytes[i] == kNextPadOff;
		}
		waiting_.erase(waiting_.begin(), waiting_.begin() + std::ptrdiff_t(moved.queued));
		for (size_t i = 0; i < moved.drained; i++) {
			read(fromFirmware[i], changes);
		}
		if (moved.queued < bytes.size()) {
			full = true; // What's left, turns and commands included, waits for a later pump
		}
		bool gated = held;
		while (!gated && !full && !waiting_.empty() && !std::holds_alternative<uint8_t>(waiting_.front())) {
			if (auto const* turn = std::get_if<Turn>(&waiting_.front())) {
				port_.turn(turn->encoder, turn->detents);
			}
			else if (auto* inTurn = std::get_if<InTurn>(&waiting_.front())) {
				auto const call = std::move(inTurn->then);
				waiting_.pop_front(); // First: what it calls may ask for more
				call();
				continue;
			}
			else {
				auto const& asked = std::get<Asked>(waiting_.front());
				if (!port_.command(asked.command, asked.song)) {
					gated = true; // It, and what's behind it, wait for a later pump
					break;
				}
				gated = port_.commandHolds();
			}
			waiting_.pop_front();
		}
		if ((fromFirmware.empty() || moved.drained < fromFirmware.size()) && (full || gated || waiting_.empty())) {
			break;
		}
	}
	return changes;
}

bool PicFrontPanel::scrollWaiting() {
	return port_.commandHolds() || std::ranges::any_of(waiting_, [](auto const& verb) {
		auto const* asked = std::get_if<Asked>(&verb);
		return asked != nullptr && std::holds_alternative<command_path::ScrollBy>(asked->command);
	});
}

void PicFrontPanel::read(uint8_t byte, Changes& changes) {
	message_.push_back(byte);
	uint8_t const first = message_[0];
	if (message_.size() < messageLength(first)) {
		return;
	}
	if (first >= kSetColourForTwoColumns && first < kSetColourForTwoColumns + kColumns / 2) {
		int const leftColumn = 2 * (first - kSetColourForTwoColumns);
		for (int i = 0; i < 2 * kRows; i++) {
			Pad const pad{leftColumn + i / kRows, i % kRows};
			uint8_t const* rgb = &message_[1 + 3 * i];
			mirror_.pads[pad.x][pad.y] = {rgb[0], rgb[1], rgb[2]};
			changes.pads.push_back(pad);
		}
	}
	else if (first >= kSetLedOff && first < kSetLedOn + kLeds) {
		bool const on = first >= kSetLedOn;
		int const led = first - (on ? kSetLedOn : kSetLedOff);
		Button const at{led % kLedColumns, led / kLedColumns};
		mirror_.leds[at.x][at.y] = on;
		changes.leds.push_back(at);
	}
	else if (first == kSetGoldKnob0Indicators || first == kSetGoldKnob0Indicators + 1) {
		int const knob = first - kSetGoldKnob0Indicators;
		for (int i = 0; i < kKnobIndicatorLeds; i++) {
			mirror_.knobIndicators[knob][i] = message_[1 + i];
		}
		changes.knobIndicators[knob] = true;
	}
	message_.clear();
}

} // namespace front_panel
