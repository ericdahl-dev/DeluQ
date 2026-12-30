// For the tests of an export (track_files_tests.cpp, clip_loops_tests.cpp): its WAVs read back as another program would, and a song's text changed.
#pragma once
#include "CppUTest/TestHarness.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace exported {

/// A WAV file's frames, as whole 24-bit numbers.
struct Audio {
	int channels = 0;
	std::vector<int32_t> left;
	std::vector<int32_t> right;
	[[nodiscard]] int32_t peak(size_t from = 0, size_t to = SIZE_MAX) const {
		int32_t most = 0;
		for (size_t i = from; i < std::min(to, left.size()); i++) {
			most = std::max({most, std::abs(left[i]), std::abs(right[i])});
		}
		return most;
	}
	/// The first frame louder than -80 dBFS.
	[[nodiscard]] size_t starts() const {
		size_t i = 0;
		while (i < left.size() && std::max(std::abs(left[i]), std::abs(right[i])) < 839) {
			i++;
		}
		return i;
	}
};
inline uint32_t number(std::vector<uint8_t> const& b, size_t at, int bytes) {
	uint32_t v = 0;
	for (int i = 0; i < bytes; i++) {
		v |= uint32_t(b.at(at + i)) << (8 * i);
	}
	return v;
}
inline Audio read(std::filesystem::path const& path) {
	std::ifstream in(path, std::ios::binary);
	std::vector<uint8_t> const b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	CHECK(b.size() > 44);
	STRCMP_EQUAL("RIFF", std::string(b.begin(), b.begin() + 4).c_str());
	UNSIGNED_LONGS_EQUAL(b.size() - 8, number(b, 4, 4));
	STRCMP_EQUAL("WAVEfmt ", std::string(b.begin() + 8, b.begin() + 16).c_str());
	LONGS_EQUAL(1, number(b, 20, 2)); // PCM
	Audio audio;
	audio.channels = int(number(b, 22, 2));
	LONGS_EQUAL(44100, number(b, 24, 4));
	LONGS_EQUAL(44100 * 3 * audio.channels, number(b, 28, 4));
	LONGS_EQUAL(3 * audio.channels, number(b, 32, 2));
	LONGS_EQUAL(24, number(b, 34, 2));
	STRCMP_EQUAL("data", std::string(b.begin() + 36, b.begin() + 40).c_str());
	uint32_t const size = number(b, 40, 4);
	UNSIGNED_LONGS_EQUAL(b.size(), 44 + size + (size & 1)); // a chunk's length is even
	auto const sample = [&](size_t at) { return int32_t(number(b, at, 3) << 8) >> 8; };
	size_t const frame = 3 * audio.channels;
	for (size_t at = 44; at + frame <= 44 + size; at += frame) {
		audio.left.push_back(sample(at));
		audio.right.push_back(sample(at + frame - 3));
	}
	return audio;
}
inline void replace(std::string& text, std::string const& from, std::string const& to, size_t after = 0) {
	size_t const at = text.find(from, after);
	CHECK_TEXT(at != std::string::npos, from.c_str());
	text.replace(at, from.size(), to);
}

} // namespace exported
