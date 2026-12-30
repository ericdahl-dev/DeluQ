/* SPDX-License-Identifier: GPL-3.0-or-later */
// How an audio clip's take ended, in the header of its own WAV file. A song saved in the middle of a take can't know how long
// that becomes, where it starts and ends, the tempo it may set, or whether the clip gets it at all; and worked out from the
// file's length afterward, swing, a tempo changed on the way, another machine's clock and the arranger's zoom each make that wrong.
// So it is written down as the take ends, and such a song has it from there when it is loaded (engine patch 0121).
//
// It is a RIFF chunk of its own, "dluq", before the sound: a Deluge and other programs pass over it. The whole header is in the
// file's first sector, which a card writes whole or not at all: after a power cut the take has ended, or it still goes on.
//
// Plain C++ with no firmware.
#pragma once

#include <array>
#include <cstdint>
#include <cstring>

namespace hosted {

struct TakeEnd {
	enum class State : uint32_t {
		GOING_ON,  ///< Or the power went, or the card failed, before its end
		WHOLE,     ///< It got to its end, and became the clip's
		BROKE_OFF, ///< It was stopped before that. An overdub didn't become the clip's
	};
	State state = State::GOING_ON;
	uint32_t start = 0;   ///< The clip's start in the sample
	uint32_t end = 0;     ///< And its end, past the sample's if the take broke off. 0: the song's tempo says
	uint32_t length = 0;  ///< The clip's, in ticks. 0: not known, as with a take that is given up with its song
	uint32_t samples = 0; ///< In all of the recording: a file with fewer lacks its rest
	uint64_t tempo = 0;   ///< That the take set, as Song::timePerTimerTickBig. 0: none

	bool operator==(TakeEnd const&) const = default;

	static constexpr uint32_t kName = 'd' | 'l' << 8 | 'u' << 16 | 'q' << 24;
	static constexpr uint32_t kBytes = 32;                ///< The chunk's contents
	static constexpr uint32_t kChunkBytes = 8 + kBytes; ///< With its name and size

	void write(char* contents) const {
		std::array<uint32_t, kBytes / 4> const words{kVersion, static_cast<uint32_t>(state), start, end, length, samples,
		                                             static_cast<uint32_t>(tempo), static_cast<uint32_t>(tempo >> 32)};
		std::memcpy(contents, words.data(), kBytes);
	}
	/// What isn't there, is a later version's or can't be is a take that goes on.
	static TakeEnd read(char const* contents, uint32_t longest) {
		std::array<uint32_t, kBytes / 4> words;
		std::memcpy(words.data(), contents, kBytes);
		TakeEnd read{.state = static_cast<State>(words[1]), .start = words[2], .end = words[3], .length = words[4],
		             .samples = words[5], .tempo = words[6] | static_cast<uint64_t>(words[7]) << 32};
		bool const ends = read.state == State::WHOLE || read.state == State::BROKE_OFF;
		if (words[0] != kVersion || !ends || read.length > longest || (read.end != 0 && read.end <= read.start)) {
			return {};
		}
		return read;
	}

private:
	static constexpr uint32_t kVersion = 1;
};

} // namespace hosted
