// The card clock: when a frame given to the sound card is heard. The card plays by a crystal of its own, some tens of parts
// in a million off the host's clock, so the answer is a line, host time against frames played, fitted to readings the
// player takes: so many frames given to the card, so many still in it, at this time (docs/studies/outputs-and-link.md, L1).
//
// A single reading can be off by a millisecond or more, either way. Late: the card says what it has played only as its
// transfers end, those ends sometimes come in bunches, and the thread that asks may be held up. Early: between two
// transfers the USB driver reckons by the bus's millisecond ticks, and counts a whole one as gone by though it came a moment after the
// transfer (snd_usb_pcm_delay()): on the board 1 reading in 80. So of each block of readings (0.4 s) the middle one counts, by
// how late it is, and the line goes through the last 64 of those (24 s). A few readings far off, or a stall, move nothing.
//
// Pure: no clock is read and no card asked here. The player writes, any thread reads the line (latest_slot.h).
// Nothing waits or allocates.
#pragma once
#include "latest_slot.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace host_audio {

/// Host time against frames played, both counted from wherever their counts began.
struct CardLine {
	static constexpr double kNominalNs = 1e9 / 44100; ///< A frame's time at the rate the card was asked for

	uint64_t frame = 0; ///< This frame
	int64_t ns = 0;     ///< is heard at this time,
	double nsPerFrame = kNominalNs; ///< and each one after it this much later
	bool rateKnown = false;         ///< Whether that is measured, or still the nominal rate

	[[nodiscard]] int64_t heardAt(uint64_t of) const {
		return ns + (int64_t)std::llround((double)(int64_t)(of - frame) * nsPerFrame);
	}
	/// How many frames it has played by this time.
	[[nodiscard]] int64_t playedBy(int64_t at) const {
		return (int64_t)frame + (int64_t)std::llround((double)(at - ns) / nsPerFrame);
	}
	/// How fast the card's crystal is against the host's clock, in parts per million.
	[[nodiscard]] double ppm() const { return (kNominalNs / nsPerFrame - 1) * 1e6; }
};

class CardClock {
public:
	static constexpr int kSkipped = 16;        ///< Readings left out after a start: the card's buffer is still filling
	static constexpr int kBlockReadings = 128; ///< 0.37 s, with a reading every fourth period (codec_ring.cpp)
	static constexpr size_t kBlocks = 64;      ///< The line is over this many at most, 24 s
	static constexpr size_t kLeastBlocks = 16; ///< and at least this many, 6 s: until then the rate is as it was
	static constexpr double kStepNs = 1e6;     ///< A whole block this far off the line: the card lost its place

	// The player's thread, or the one that starts and stops it while there is none.

	/// Another card, or none any more: nothing is known.
	void start() {
		rate_ = CardLine::kNominalNs;
		rateKnown_ = false;
		interrupted();
	}
	/// The same card began again (an underrun): its place is unknown, its crystal is what it was.
	void interrupted() {
		blocks_ = 0;
		readings_ = 0;
		skip_ = kSkipped;
		last_ = {};
		line_.clear();
	}
	/// The card says it has played this many frames, at this time.
	void read(uint64_t played, int64_t ns) {
		if (skip_ > 0) {
			skip_--;
			return;
		}
		block_[readings_++] = {played, ns};
		if (blocks_ == 0 && readings_ % 8 == 0) {
			Point const now = middle();
			publish({now.frame, now.ns, rate_, rateKnown_});
		}
		if (readings_ == kBlockReadings) {
			endBlock(middle());
			readings_ = 0;
		}
	}

	/// From any thread: the line now. False if nothing is known yet, or newer lines overtook each try.
	bool line(CardLine& line) const {
		std::optional<CardLine> const last = line_.read();
		if (last) {
			line = *last;
		}
		return last.has_value();
	}

private:
	struct Point {
		uint64_t frame;
		int64_t ns;
	};
	/// How much later the first came than the second, at the rate known.
	[[nodiscard]] double lateness(Point const& a, Point const& b) const {
		return (double)(a.ns - b.ns) - (double)(int64_t)(a.frame - b.frame) * rate_;
	}
	/// The middle one of the block's readings so far, by how late they are.
	[[nodiscard]] Point middle() const {
		std::array<Point, kBlockReadings> readings = block_;
		auto const half = readings.begin() + readings_ / 2;
		std::nth_element(readings.begin(), half, readings.begin() + readings_,
		                 [this](Point const& a, Point const& b) { return lateness(a, block_[0]) < lateness(b, block_[0]); });
		return *half;
	}
	[[nodiscard]] Point const& point(size_t back) const { return points_[(blocks_ - 1 - back) % kBlocks]; }

	void endBlock(Point const& now) {
		if (blocks_ >= kLeastBlocks && std::abs((double)(now.ns - last_.heardAt(now.frame))) > kStepNs) {
			blocks_ = 0; // it goes on from here, at the rate it had
		}
		points_[blocks_ % kBlocks] = now;
		blocks_++;
		if (blocks_ >= kLeastBlocks) {
			fit();
		}
		else { // too few for a rate
			publish({now.frame, now.ns, rate_, rateKnown_});
		}
	}
	/// The least squares line through the blocks there are.
	void fit() {
		size_t const n = std::min(blocks_, kBlocks);
		Point const newest = point(0);
		double x = 0, y = 0, xx = 0, xy = 0; // from the newest block's, small enough to square
		for (size_t back = 0; back < n; back++) {
			auto const frames = (double)(int64_t)(point(back).frame - newest.frame);
			auto const ns = (double)(point(back).ns - newest.ns);
			x += frames;
			y += ns;
			xx += frames * frames;
			xy += frames * ns;
		}
		double const spread = (double)n * xx - x * x;
		if (spread <= 0) {
			return; // no frames between them: a card that stands still
		}
		rate_ = ((double)n * xy - x * y) / spread;
		rateKnown_ = true;
		publish({newest.frame, newest.ns + (int64_t)std::llround((y - rate_ * x) / (double)n), rate_, true});
	}
	void publish(CardLine const& line) {
		last_ = line;
		line_.put(line);
	}

	double rate_ = CardLine::kNominalNs;
	bool rateKnown_ = false;
	int skip_ = kSkipped;
	int readings_ = 0; ///< Of the block now
	std::array<Point, kBlockReadings> block_{};
	std::array<Point, kBlocks> points_{};
	size_t blocks_ = 0; ///< Since the start or the interruption
	CardLine last_{};
	latest::Slot<CardLine> line_; ///< Nothing in it while nothing is known
};

} // namespace host_audio
