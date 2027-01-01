/* SPDX-License-Identifier: GPL-3.0-or-later */
// What a track rendered, for each of the audio tracks that let it through (monitor it): the first of them has it rendered, the others
// take the same sound (engine patch 0137). Kept for one render of the song, a block at a time. On the audio thread: the room is
// there from the start, for kTracks such tracks at once; there is none for more, which are rendered for each as on a Deluge.
//
// Plain C++ with no firmware.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace hosted {

class SharedRenders {
public:
	static constexpr size_t kTracks = 8;
	static constexpr size_t kMostSamples = 128;

	struct Render {
		void const* track = nullptr;
		uint32_t block = 0;
		int32_t reverbAmount = 0; ///< That it was sent to the reverb with
		std::array<int32_t, 2 * kMostSamples> sound; ///< Left and right in turn
		std::array<int32_t, kMostSamples> reverb;    ///< What it adds to the reverb's input
	};

	/// The song is about to be rendered once more: nothing has been yet.
	void nextBlock() { block_++; }
	/// What this track has rendered in this block, or nullptr.
	Render* of(void const* track) {
		auto const found = std::ranges::find_if(renders_, [&](Render const& one) { return one.block == block_ && one.track == track; });
		return found == renders_.end() ? nullptr : &*found;
	}
	/// Silent room for this track to render so many samples into, or nullptr.
	Render* begin(void const* track, size_t samples) {
		auto const free = std::ranges::find_if(renders_, [&](Render const& one) { return one.block != block_; });
		if (free == renders_.end() || samples > kMostSamples) {
			return nullptr;
		}
		free->track = track;
		free->block = block_;
		std::fill_n(free->sound.begin(), 2 * samples, 0);
		std::fill_n(free->reverb.begin(), samples, 0);
		return &*free;
	}

private:
	uint32_t block_ = 1;
	std::array<Render, kTracks> renders_{};
};

} // namespace hosted
