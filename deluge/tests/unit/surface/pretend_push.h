// A pretend Push 2 for the tests: its LED palette, its pads' and buttons' LEDs and its MIDI mode, kept as the Push 2
// keeps them, over as many runs of DeluQ as a test makes. A run that ends without its goodbye leaves its colors in it;
// only a power cycle brings its own back. It answers what the Push 2 doc (Ableton's "Push 2 MIDI and Display Interface
// Manual") says it answers: Get LED Color Palette Entry (04), Set MIDI Mode (0A) and the identity request.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace pretend {
using Bytes = std::vector<uint8_t>;
/// A palette entry as the Push 2 holds it: r, g, b and w, 0 to 255.
using Entry = std::array<uint8_t, 4>;

/// Entries 1 to 63 (index 0 to 62) as a real Push 2 (firmware 1.0 build 71) gave them on 2026-12-13, in a board run's
/// log. None of them is DeluQ's color for its entry.
constexpr std::array<Entry, 63> kFactory{{
    {255, 64, 50, 2}, {128, 4, 0, 4}, {201, 60, 0, 6}, {172, 31, 0, 8}, {140, 80, 24, 10}, {73, 24, 4, 12},
    {250, 220, 59, 14}, {255, 197, 22, 16}, {182, 255, 14, 18}, {121, 255, 24, 20}, {52, 194, 22, 22},
    {79, 138, 4, 24}, {98, 255, 85, 26}, {41, 125, 83, 28}, {38, 158, 114, 30}, {49, 173, 255, 32}, {54, 99, 252, 34},
    {26, 52, 255, 36}, {28, 12, 230, 38}, {21, 57, 153, 40}, {57, 55, 255, 42}, {87, 34, 255, 44}, {151, 43, 255, 46},
    {133, 33, 120, 48}, {255, 16, 50, 50}, {255, 43, 212, 52}, {166, 52, 33, 54}, {153, 86, 40, 56},
    {135, 103, 0, 58}, {144, 130, 31, 60}, {74, 135, 0, 62}, {0, 127, 18, 64}, {24, 83, 178, 66}, {98, 75, 173, 68},
    {115, 58, 103, 70}, {248, 188, 175, 72}, {255, 155, 118, 74}, {255, 191, 95, 76}, {217, 175, 113, 78},
    {255, 244, 128, 80}, {191, 186, 105, 80}, {188, 204, 136, 81}, {174, 255, 153, 81}, {124, 221, 159, 82},
    {137, 180, 125, 82}, {128, 243, 255, 83}, {122, 206, 252, 83}, {104, 161, 211, 84}, {133, 143, 194, 85},
    {187, 170, 242, 85}, {205, 187, 228, 86}, {239, 139, 176, 86}, {133, 157, 140, 87}, {107, 117, 110, 87},
    {132, 144, 155, 88}, {106, 112, 117, 88}, {136, 133, 157, 89}, {108, 106, 117, 90}, {157, 133, 156, 90},
    {116, 106, 116, 91}, {156, 157, 133, 91}, {116, 117, 106, 92}, {157, 132, 132, 92},
}};

class Push {
public:
	Push() { powerCycle(); }

	/// Switched off and on: its own colors, dark, in Live mode (Push 2 doc, MIDI Mode: the mode it starts in).
	void powerCycle() {
		std::copy(kFactory.begin(), kFactory.end(), held_.begin() + 1);
		applied_ = held_;
		pads.fill(0);
		buttons.fill(0);
		userMode = false;
	}

	/// A whole sysex message from DeluQ: the reply, or nothing if there is none.
	Bytes sysex(std::span<uint8_t const> m) {
		static constexpr uint8_t kHeader[] = {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01};
		if (m.size() == 6 && m[1] == 0x7E) {
			// The doc's example reply (version 1.0, build 47)
			return {0xF0, 0x7E, 0x01, 0x06, 0x02, 0x00, 0x21, 0x1D, 0x67, 0x32, 0x02, 0x00,
			        0x01, 0x00, 0x2F, 0x00, 0x73, 0x4D, 0x1F, 0x08, 0x00, 0x01, 0xF7};
		}
		if (m.size() < 8 || !std::equal(std::begin(kHeader), std::end(kHeader), m.begin())) {
			return {};
		}
		if (m[6] == 0x0A) {
			userMode = m[7] == 1;
			return {m.begin(), m.end()};
		}
		if (m[6] == 0x03 && m.size() == 17) {
			for (int k = 0; k < 4; k++) {
				held_[m[7]][k] = uint8_t(m[8 + 2 * k] | m[9 + 2 * k] << 7);
			}
			setsTaken++;
		}
		else if (m[6] == 0x05) {
			applied_ = held_;
		}
		else if (m[6] == 0x04 && m.size() == 9) {
			Bytes reply{std::begin(kHeader), std::end(kHeader)};
			reply.insert(reply.end(), {0x04, m[7]});
			for (uint8_t const level : held_[m[7]]) {
				reply.insert(reply.end(), {uint8_t(level & 0x7F), uint8_t(level >> 7)});
			}
			reply.push_back(0xF7);
			return reply;
		}
		return {};
	}
	/// A channel message from DeluQ: a pad's LED (note on) or a button's (control change).
	void message(uint8_t status, uint8_t data1, uint8_t data2) {
		(status == 0x90 ? pads : buttons)[data1 & 0x7F] = data2;
	}

	/// Whether every entry DeluQ changes is the Push 2's own again, and shown so (reapplied).
	bool factoryColors() const {
		return std::equal(kFactory.begin(), kFactory.end(), held_.begin() + 1) && applied_ == held_;
	}
	/// An entry, 1 to 63, as it is held now.
	Entry entry(int i) const { return held_[size_t(i)]; }
	bool dark() const {
		auto const off = [](uint8_t value) { return value == 0; };
		return std::ranges::all_of(pads, off) && std::ranges::all_of(buttons, off);
	}

	std::array<uint8_t, 128> pads{};
	std::array<uint8_t, 128> buttons{};
	bool userMode = false;
	int setsTaken = 0; ///< Set LED Color Palette Entry messages taken, over its life

private:
	std::array<Entry, 128> held_{};    ///< The palette in its memory
	std::array<Entry, 128> applied_{}; ///< The one its LEDs show: Reapply Color Palette (05) takes the one held
};
} // namespace pretend
