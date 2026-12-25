// The encoders' pins (host_encoder_pins.h). A turn is queued as a count of detents, which any thread adds to; the
// firmware's thread, reading the pins, takes the count when the pins are at rest and walks them round the quadrature
// cycle, four pin changes a detent (and two more for a gold knob, below), one change each time it has read both of an
// encoder's pins.
#include "host_encoder_pins.h"
#include "serial_ports.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>

namespace host_encoder_pins {
namespace {
using DelugeEncoder = front_panel::Encoder;

// Each encoder's pins, on port 1, as hid/encoders.cpp's kEncoderIrqMap has them (A is its irqPin, B its compPin),
// whether the firmware inverts the direction it decodes, and whether it's a gold knob (ContinuousEncoder, every edge
// counted) rather than a black, detented one.
struct EncoderPins {
	DelugeEncoder encoder;
	uint8_t a;
	uint8_t b;
	bool invert;
	bool gold;
};
constexpr uint8_t kPort = 1;
constexpr EncoderPins kPins[] = {
    {DelugeEncoder::SCROLL_Y, 8, 10, false, false},
    {DelugeEncoder::SCROLL_X, 11, 12, false, false},
    {DelugeEncoder::TEMPO, 6, 7, true, false},
    {DelugeEncoder::SELECT, 3, 2, true, false},
    {DelugeEncoder::MOD_1, 5, 4, false, true},
    {DelugeEncoder::MOD_0, 0, 15, false, true},
};

// The A/B levels round one cycle, bits AB, in the order the firmware decodes as positive (encoder_quadrature.h:
// 00 -> 01 -> 11 -> 10 -> 00). Four pin changes make a detent.
constexpr uint8_t kCycle[4] = {0b00, 0b01, 0b11, 0b10};
constexpr int kChangesPerDetent = 4;
// A gold knob counts every edge, but the firmware confirms each one change late (encoder_quadrature.h), so a turn's
// last edge would wait for the knob's next turn the same way, and a turn the other way would retrace it instead: a
// first turn of N detents would be 4N - 1 edges, a reversal 4N - 2. After its last change, a gold knob's turn goes one
// change on past rest, which confirms that edge, and back, which the decoder takes as a bounce (one pin back where it
// was confirmed): every turn is then 4N edges, and leaves the decoder at rest with nothing pending. The black encoders'
// detent thresholds (DetentedEncoder: 3, 4, then 2 after a reversal) already count the late edges right.
constexpr int kGoldConfirmingChanges = 2;
// The most detents a turn asks for either way (host_encoder_pins.h).
constexpr int kMostDetents = 1000;

// The pins rest at kCycle[0], both low: host_main::boot() doesn't call encoders::init() (it sets up their interrupts),
// so the firmware's decoders keep their starting state, both pins low (QuadratureDecoder), and every turn starts and
// ends there. A turn is whole detents, so the firmware counts it as the Deluge counts a turn of the knob: each change
// confirmed one change late, the black encoders' detents from their own thresholds.
// If a profile ever calls encoders::init(), it starts the black encoders' decoders at their detent's rest instead
// (DetentedEncoder::kRestA and kRestB, both high), and this rest must follow: the HeadlessEncoders tests would fail.
struct Encoder {
	/// Detents asked for and not yet begun: any thread adds, the firmware's thread takes. Turns asked for before it
	/// takes them add up, as the firmware's own detent count does between runs of its encoder task.
	std::atomic<int> queued{0};
	// The rest is the firmware's thread's alone.
	int phase = 0;       ///< Where in kCycle the pins are
	int changesLeft = 0; ///< Pin changes left in the turn being made
	int step = 0;        ///< +1 or -1 through kCycle
	int detentsLeft = 0; ///< Detents left to give (giveDetentsTo())
	bool unread = false; ///< Whether the firmware has yet to read the pins' last change
	// Whether the firmware has read each pin since the pins last changed. Both are read for each sample it decodes, in
	// either order (poll_encoder_pins() reads them as one call's two arguments), so a change waits for both.
	bool readA = false;
	bool readB = false;
};
Encoder encoders[front_panel::kEncoders];

void (*giveDetent)(DelugeEncoder, int) = nullptr; // giveDetentsTo()'s, the firmware's thread's

/// The turns that wait for the presses before them: turnAfter()'s thread puts them in, the firmware's takes them out.
class Waiting {
public:
	struct Turn {
		uint32_t picBytes;
		DelugeEncoder encoder;
		int detents;
	};
	bool put(Turn const& turn) {
		uint32_t const end = end_.load(std::memory_order_relaxed);
		if (end - begin_.load(std::memory_order_acquire) == kMostWaiting) {
			return false;
		}
		turns_[end % kMostWaiting] = turn;
		end_.store(end + 1, std::memory_order_release);
		return true;
	}
	/// The first, if the firmware has read the bytes before it.
	Turn const* next() const {
		uint32_t const begin = begin_.load(std::memory_order_relaxed);
		if (begin == end_.load(std::memory_order_acquire)) {
			return nullptr;
		}
		Turn const& first = turns_[begin % kMostWaiting];
		return int32_t(serial_ports::picBytesRead() - first.picBytes) >= 0 ? &first : nullptr;
	}
	/// All of them, whether the bytes before them have been read or not.
	void dropAll() { begin_.store(end_.load(std::memory_order_acquire), std::memory_order_release); }
	void drop() { begin_.store(begin_.load(std::memory_order_relaxed) + 1, std::memory_order_release); }

private:
	std::array<Turn, kMostWaiting> turns_{};
	std::atomic<uint32_t> begin_{0};
	std::atomic<uint32_t> end_{0};
};
constinit Waiting waiting;

// Once the firmware has read both pins as they are, one pin changes, if a turn is under way or waiting.
void advance(EncoderPins const& pins, Encoder& e) {
	e.unread = false;
	while (auto const* turn = waiting.next()) {
		encoders[int(turn->encoder)].queued.fetch_add(turn->detents, std::memory_order_relaxed);
		waiting.drop();
	}
	if (giveDetent != nullptr && !pins.gold && e.changesLeft == 0) {
		e.detentsLeft += e.queued.exchange(0, std::memory_order_relaxed);
		if (e.detentsLeft != 0) {
			int const one = e.detentsLeft > 0 ? 1 : -1;
			e.detentsLeft -= one;
			giveDetent(pins.encoder, one);
		}
		return;
	}
	if (e.changesLeft == 0) {
		const int detents = e.queued.exchange(0, std::memory_order_relaxed);
		if (detents != 0) {
			// Counterclockwise is the cycle backward; an inverted encoder's is the other way round.
			e.changesLeft = kChangesPerDetent * std::abs(detents) + (pins.gold ? kGoldConfirmingChanges : 0);
			e.step = (detents > 0) != pins.invert ? 1 : -1;
		}
	}
	if (e.changesLeft > 0) {
		const bool stepBack = pins.gold && e.changesLeft == 1;
		e.phase = (e.phase + (stepBack ? -e.step : e.step) + 4) % 4;
		e.changesLeft--;
		e.unread = true;
	}
}
} // namespace

void turn(DelugeEncoder encoder, int detents) {
	const int index = int(encoder);
	if (index < 0 || index >= front_panel::kEncoders) {
		return;
	}
	encoders[index].queued.fetch_add(std::clamp(detents, -kMostDetents, kMostDetents), std::memory_order_relaxed);
}

void turnAfter(uint32_t picBytes, DelugeEncoder encoder, int detents) {
	const int index = int(encoder);
	if (index < 0 || index >= front_panel::kEncoders) {
		return;
	}
	if (!waiting.put({picBytes, encoder, std::clamp(detents, -kMostDetents, kMostDetents)})) {
		turn(encoder, detents);
	}
}

bool turning() {
	return waiting.next() != nullptr || std::ranges::any_of(encoders, [](Encoder const& e) {
		return e.queued.load(std::memory_order_relaxed) != 0 || e.changesLeft > 0 || e.detentsLeft != 0 || e.unread;
	});
}

void forget() {
	waiting.dropAll();
	for (auto const& pins : kPins) {
		Encoder& e = encoders[int(pins.encoder)];
		e.queued.store(0, std::memory_order_relaxed);
		e.detentsLeft = 0;
		int const confirming = pins.gold ? kGoldConfirmingChanges : 0;
		if (e.changesLeft > confirming) {
			e.changesLeft = (e.changesLeft - confirming) % kChangesPerDetent + confirming;
		}
	}
}

void giveDetentsTo(void (*detent)(DelugeEncoder, int)) {
	giveDetent = detent;
}

std::optional<uint16_t> read(uint8_t port, uint8_t pin) {
	if (port != kPort) {
		return std::nullopt;
	}
	for (auto const& pins : kPins) {
		if (pin != pins.a && pin != pins.b) {
			continue;
		}
		Encoder& e = encoders[int(pins.encoder)];
		const uint8_t levels = kCycle[e.phase];
		const uint16_t level = pin == pins.a ? levels >> 1 : levels & 1;
		(pin == pins.a ? e.readA : e.readB) = true;
		if (e.readA && e.readB) {
			e.readA = e.readB = false;
			advance(pins, e);
		}
		return level;
	}
	return std::nullopt;
}
} // namespace host_encoder_pins
