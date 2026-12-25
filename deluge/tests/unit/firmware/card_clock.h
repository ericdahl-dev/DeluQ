// The card clock: when a frame given to the sound card is heard. The card plays by a crystal of its own, some tens of parts
// in a million off the host's clock, so the answer is a line, host time against frames played, fitted to readings the
// player takes: so many frames given to the card, so many still in it, at this time (docs/studies/outputs-and-link.md, L1).
//
// A single reading can be late by a few milliseconds, never early: the card says what it has played only as its transfers
// end, those ends sometimes come in bunches, and the thread that asks may be held up. So of each block of readings (0.4 s)
// only the one that is least late counts, and the line goes through the last 64 of those (24 s). One late reading,
// or a stall, moves nothing.
//
// Pure: no clock is read and no card asked here. The player writes, any thread reads the line (a sequence lock: the player
// never waits). Nothing allocates.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>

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
		publish({}, false);
	}
	/// The card had played this many frames by this time, or more.
	void read(uint64_t played, int64_t ns) {
		if (skip_ > 0) {
			skip_--;
			return;
		}
		Point const now{played, ns};
		if (readings_ == 0 || lateness(now, best_) < 0) {
			best_ = now;
		}
		readings_++;
		if (blocks_ == 0 && readings_ % 8 == 0) {
			publish({best_.frame, best_.ns, rate_, rateKnown_}, true);
		}
		if (readings_ == kBlockReadings) {
			readings_ = 0;
			endBlock();
		}
	}

	/// From any thread: the line now. False if nothing is known yet, or each try met a write.
	bool line(CardLine& line) const {
		constexpr int kTries = 64;
		for (int tries = 0; tries < kTries; tries++) {
			uint32_t const before = sequence_.load(std::memory_order_acquire);
			if (before & 1) {
				continue;
			}
			Words words;
			for (size_t i = 0; i < words.size(); i++) {
				words[i] = published_[i].load(std::memory_order_relaxed);
			}
			std::atomic_thread_fence(std::memory_order_acquire);
			if (sequence_.load(std::memory_order_relaxed) == before) {
				if (words[3] == 0) {
					return false;
				}
				line = {words[0], (int64_t)words[1], std::bit_cast<double>(words[2]), words[3] == 2};
				return true;
			}
		}
		return false;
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
	[[nodiscard]] Point const& block(size_t back) const { return points_[(blocks_ - 1 - back) % kBlocks]; }

	void endBlock() {
		if (blocks_ >= kLeastBlocks && std::abs((double)(best_.ns - last_.heardAt(best_.frame))) > kStepNs) {
			blocks_ = 0; // it goes on from here, at the rate it had
		}
		points_[blocks_ % kBlocks] = best_;
		blocks_++;
		if (blocks_ >= kLeastBlocks) {
			fit();
			return;
		}
		// Too few for a rate: the least late of the last few, since at a rate that is off the older ones mislead.
		Point least = block(0);
		for (size_t back = 1; back < std::min<size_t>(blocks_, 4); back++) {
			if (lateness(block(back), least) < 0) {
				least = block(back);
			}
		}
		publish({least.frame, least.ns, rate_, rateKnown_}, true);
	}
	/// The least squares line through the blocks there are.
	void fit() {
		size_t const n = std::min(blocks_, kBlocks);
		Point const newest = block(0);
		double x = 0, y = 0, xx = 0, xy = 0; // from the newest block's, small enough to square
		for (size_t back = 0; back < n; back++) {
			auto const frames = (double)(int64_t)(block(back).frame - newest.frame);
			auto const ns = (double)(block(back).ns - newest.ns);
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
		publish({newest.frame, newest.ns + (int64_t)std::llround((y - rate_ * x) / (double)n), rate_, true}, true);
	}
	void publish(CardLine const& line, bool known) {
		last_ = line;
		Words const words{line.frame, (uint64_t)line.ns, std::bit_cast<uint64_t>(line.nsPerFrame),
		                  known ? (line.rateKnown ? 2u : 1u) : 0u};
		uint32_t const at = sequence_.load(std::memory_order_relaxed);
		sequence_.store(at + 1, std::memory_order_relaxed);
		std::atomic_thread_fence(std::memory_order_release);
		for (size_t i = 0; i < words.size(); i++) {
			published_[i].store(words[i], std::memory_order_relaxed);
		}
		sequence_.store(at + 2, std::memory_order_release);
	}

	double rate_ = CardLine::kNominalNs;
	bool rateKnown_ = false;
	int skip_ = kSkipped;
	int readings_ = 0; ///< Of the block now
	Point best_{};     ///< Its least late
	std::array<Point, kBlocks> points_{};
	size_t blocks_ = 0; ///< Since the start or the interruption
	CardLine last_{};

	using Words = std::array<uint64_t, 4>;
	std::atomic<uint32_t> sequence_{0}; ///< Odd while the line is written
	std::array<std::atomic<uint64_t>, 4> published_{};
	static_assert(std::atomic<uint64_t>::is_always_lock_free);
};

} // namespace host_audio
