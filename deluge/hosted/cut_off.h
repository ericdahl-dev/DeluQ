/* SPDX-License-Identifier: GPL-3.0-or-later */
// Whether a song, kit or synth file was cut off: a copy that broke off, or a disk that filled up, leaves a file that starts
// as one and has no end. The firmware reads such a file as far as it goes and says nothing. For the loading of songs (engine
// patch 0080) and of presets (0085), and the share sync's copies to the card. Samples are in sample_cut_off.h.
//
// Every file the firmware writes ends by closing its outermost element, </song> say, and a Deluge reads a song back after a
// save to see that it does (FileWriter::verifyWrittenFile()). So the look is at two pieces: the start, for what the
// outermost element is, and the end, for its closing. A few blanks, line ends or zeros after it, or a comment, are no
// matter. JSON ends with a brace.
//
// In doubt a file is whole: one whose outermost element isn't found in the first piece, or that can't be read, or that ends
// in a comment, which the firmware never writes. A JSON file cut just behind an inner brace isn't noticed either.
//
// Plain C++ with no firmware.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

extern "C" {
#if __has_include("fatfs/ff.h")
#include "fatfs/ff.h"
#else
#include "ff.h"
#endif
}

namespace hosted {

/// read(offset, to, size) reads that many bytes of the file from there, and says whether it could.
template <typename Read>
bool cutOff(uint64_t size, Read&& read) {
	constexpr size_t kPiece = 1024;
	constexpr std::string_view kBlanks{" \t\r\n\0", 5};
	char piece[kPiece];

	size_t const headSize = std::min<uint64_t>(size, kPiece);
	if (headSize == 0 || !read(uint64_t{0}, piece, headSize)) {
		return false;
	}
	std::string_view const head{piece, headSize};
	size_t const first = head.find_first_not_of(kBlanks);
	bool const json = first != std::string_view::npos && head[first] == '{';
	std::string_view closing;
	if (!json) {
		// What a comment says is no element
		for (size_t at = head.find("<!--"); at != std::string_view::npos; at = head.find("<!--", at)) {
			size_t const end = head.find("-->", at + 4);
			if (end == std::string_view::npos) {
				break; // an element before it is still found
			}
			std::fill(piece + at, piece + end + 3, ' ');
		}
		size_t const text = std::min(head.find("<!--"), head.size());
		size_t rootAt = std::string_view::npos;
		// "synth" is what old firmware called a sound's
		for (std::string_view const end : {"</song", "</kit", "</sound", "</synth"}) {
			std::string_view const name = end.substr(2);
			for (size_t at = head.find(name, 1); at != std::string_view::npos; at = head.find(name, at + 1)) {
				size_t const after = at + name.size();
				bool const wholeName = after == head.size() || head[after] == '>' || kBlanks.contains(head[after]);
				if (head[at - 1] == '<' && wholeName && at < text) {
					if (at < rootAt) {
						rootAt = at;
						closing = end;
					}
					break;
				}
			}
		}
		if (closing.empty()) {
			return false;
		}
		// An element with nothing in it closes itself: <kit />
		char quote = 0;
		for (size_t at = rootAt; at < head.size(); at++) {
			char const c = head[at];
			if (quote != 0) {
				quote = c == quote ? 0 : quote;
			}
			else if (c == '"' || c == '\'') {
				quote = c;
			}
			else if (c == '>') {
				if (head[at - 1] == '/') {
					return false;
				}
				break;
			}
		}
	}

	// The last piece that ends in something, not in blanks
	for (uint64_t end = size; end > 0;) {
		size_t const tailSize = std::min<uint64_t>(end, kPiece);
		if (!read(end - tailSize, piece, tailSize)) {
			return false;
		}
		std::string_view const tail{piece, tailSize};
		size_t const last = tail.find_last_not_of(kBlanks);
		if (last != tailSize - 1) {
			end -= last == std::string_view::npos ? tailSize : tailSize - 1 - last;
			continue;
		}
		if (json) {
			return tail[last] != '}';
		}
		if (tail.ends_with("-->")) {
			return false;
		}
		size_t const at = tail.rfind(closing);
		if (at == std::string_view::npos) {
			return true;
		}
		size_t const bracket = tail.find_first_not_of(kBlanks, at + closing.size());
		return bracket == std::string_view::npos || tail[bracket] != '>';
	}
	return false;
}

/// The same of a file on the card, open for reading, which is left where it was.
inline bool cutOff(FIL& file) {
	FSIZE_t const was = f_tell(&file);
	bool const cut = cutOff(f_size(&file), [&file](uint64_t offset, char* to, size_t size) {
		UINT got = 0;
		return f_lseek(&file, FSIZE_t(offset)) == FR_OK && f_read(&file, to, UINT(size), &got) == FR_OK && got == size;
	});
	f_lseek(&file, was);
	return cut;
}

} // namespace hosted
