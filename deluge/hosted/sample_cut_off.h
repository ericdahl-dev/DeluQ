/* SPDX-License-Identifier: GPL-3.0-or-later */
// Whether a WAV or AIFF file was cut off: a copy that broke off, or a disk that filled up. For the share sync's copies to
// the card; the engine itself plays such a file as far as it goes. Songs, kits and synths are in cut_off.h.
//
// Both kinds are chunks, each a name, a length and that many bytes, inside one whose length is the whole file's. So a file
// that was cut off says twice that there should be more of it: the outer length goes past its end, and so does the chunk
// it ends in. Both have to, for recorders and editors leave odd lengths in whole files, one of the two or both:
//  - never filled in, 0 or FFFFFFFF or near 2 GB or 4 GB, by a recorder that was switched off or wrote to a pipe;
//  - a few bytes too long, the header counted with the sound, or the padding byte after an odd length left out.
// Neither is told as cut, and in doubt a file is whole: so is one that lost no more than its last few bytes, and one that
// is no WAV or AIFF. A file that was given its full length before its bytes came, and got only some, isn't noticed: its
// lengths are right.
//
// Plain C++ with no firmware.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace hosted {

/// read(offset, to, size) reads that many bytes of the file from there, and says whether it could.
template <typename Read>
bool sampleCutOff(uint64_t size, Read&& read) {
	using namespace std::string_view_literals;
	constexpr size_t kOuterHeader = 12; // "RIFF", its length, "WAVE"
	constexpr size_t kChunkHeader = 8;
	constexpr int kMostChunks = 64; // more than any real file's; one past that is whole
	char header[kOuterHeader];

	size_t const headSize = std::min<uint64_t>(size, kOuterHeader);
	if (headSize > 0 && !read(uint64_t{0}, header, headSize)) {
		return false;
	}
	std::string_view const head{header, headSize};
	std::string_view const outer = head.substr(0, 4);
	if (headSize < kOuterHeader) { // not even a header, though perhaps the start of one: an empty file, say
		return "RIFF"sv.starts_with(outer) || "FORM"sv.starts_with(outer);
	}
	std::string_view const type = head.substr(8);
	bool const wav = outer == "RIFF" && type == "WAVE";
	bool const aiff = outer == "FORM" && (type == "AIFF" || type == "AIFC");
	if (!wav && !aiff) {
		return false;
	}
	auto const lengthAt = [&header, wav](size_t at) {
		uint32_t length = 0;
		for (size_t i = 0; i < 4; i++) {
			length = length << 8 | uint8_t(header[at + (wav ? 3 - i : i)]);
		}
		return length;
	};
	auto const neverFilledIn = [](uint32_t length) { return length == 0 || length >= 0x7FFFF000; };

	uint32_t const outerLength = lengthAt(4);
	if (neverFilledIn(outerLength) || uint64_t{outerLength} + 8 <= size) {
		return false;
	}
	bool soundSeen = false;
	uint64_t at = kOuterHeader;
	for (int i = 0; i < kMostChunks; i++) {
		if (at + kChunkHeader > size) {
			return !soundSeen; // the file ends between two chunks
		}
		if (!read(at, header, kChunkHeader)) {
			return false;
		}
		std::string_view const name{header, 4};
		if (std::any_of(name.begin(), name.end(), [](char c) { return c < ' ' || c > '~'; })) {
			return false; // no chunk: the one before had no padding, or its length is wrong
		}
		bool const sound = name == (wav ? "data"sv : "SSND"sv);
		uint32_t const length = lengthAt(4);
		if (sound && neverFilledIn(length)) {
			return false;
		}
		uint64_t const begin = at + kChunkHeader;
		uint64_t const end = begin + length;
		// As much as a length can be too long by counting the header
		uint64_t const slack = sound ? std::min<uint64_t>(begin, 4096) + 8 : soundSeen ? 8 : 0;
		if (end > size + slack) {
			return true;
		}
		soundSeen = soundSeen || sound;
		at = end + length % 2;
	}
	return false;
}

} // namespace hosted
