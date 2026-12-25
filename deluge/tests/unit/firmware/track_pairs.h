// Which track plays on which pair of the sound card's outputs, with no setting (docs/studies/outputs-and-link.md). The
// tracks that make sound take the pairs after the mix's in the Session grid's order, left to right. A track keeps its
// pair until another song is loaded: one added takes the first free pair, and one deleted leaves its pair free. A track
// with no pair is in the mix only, as they all are too.
// No firmware in it: a track is an address, compared and never followed, so one deleted since does no harm.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

class TrackPairs {
public:
	static constexpr unsigned kMaxPairs = 8;
	static constexpr size_t kMaxTracks = 64; ///< In the song's order; one past them has no pair
	struct Track {
		void const* id = nullptr;
		bool sounds = false; ///< A synth, a kit or an audio track; not MIDI or CV
		bool operator==(Track const&) const = default;
	};

	/// The song's tracks now, in its own order, which is the grid's from right to left; and the pairs the card has. Called
	/// often: it only looks again when something changed.
	void update(void const* song, std::span<Track const> tracks, unsigned pairs) {
		tracks = tracks.first(std::min(tracks.size(), kMaxTracks));
		pairs = std::min(pairs, kMaxPairs);
		if (song == song_ && pairs == pairs_ && std::ranges::equal(tracks, std::span{tracks_}.first(count_))) {
			return;
		}
		if (song != song_) {
			owners_ = {};
		}
		song_ = song;
		pairs_ = pairs;
		count_ = tracks.size();
		std::ranges::copy(tracks, tracks_.begin());
		for (unsigned pair = 0; pair < kMaxPairs; pair++) {
			bool const there = std::ranges::any_of(tracks, [&](Track const& track) { return track.id == owners_[pair]; });
			if (pair >= pairs || !there) {
				owners_[pair] = nullptr;
			}
		}
		for (size_t i = count_; i-- > 0;) {
			auto const free = std::ranges::find(owners_, nullptr);
			if (tracks[i].sounds && std::ranges::find(owners_, tracks[i].id) == owners_.end()
			    && free - owners_.begin() < std::ptrdiff_t(pairs)) {
				*free = tracks[i].id;
			}
		}
		for (size_t i = 0; i < count_; i++) {
			auto const owned = std::ranges::find(owners_, tracks[i].id);
			pairOf_[i] = owned == owners_.end() ? kNone : int8_t(owned - owners_.begin());
		}
	}
	/// The song is gone, and the next may be at its address, with tracks at its tracks'.
	void forget() { *this = {}; }
	static constexpr int8_t kNone = -1;
	/// The pair of the song's track with this index, from 0 for outputs 3 and 4; or kNone.
	[[nodiscard]] int pairOf(int32_t index) const { return index >= 0 && size_t(index) < count_ ? pairOf_[index] : kNone; }

private:
	void const* song_ = nullptr;
	unsigned pairs_ = 0;
	size_t count_ = 0;
	std::array<Track, kMaxTracks> tracks_{};
	std::array<int8_t, kMaxTracks> pairOf_{};
	std::array<void const*, kMaxPairs> owners_{}; ///< Each pair's track
};
