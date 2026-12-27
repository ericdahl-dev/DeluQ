// WAV and AIFF files made for the tests, a chunk at a time, so that a test can leave out or change any part of one.
#pragma once
#include <cstdint>
#include <string>

namespace sample_files {

inline std::string le32(uint32_t n) {
	return {char(n), char(n >> 8), char(n >> 16), char(n >> 24)};
}
inline std::string be32(uint32_t n) {
	return {char(n >> 24), char(n >> 16), char(n >> 8), char(n)};
}
inline std::string padding(std::string const& body) {
	return std::string(body.size() % 2, '\0');
}
inline std::string chunk(std::string const& name, std::string const& body) {
	return name + le32(uint32_t(body.size())) + body + padding(body);
}
inline std::string aiffChunk(std::string const& name, std::string const& body) {
	return name + be32(uint32_t(body.size())) + body + padding(body);
}
/// 44.1 kHz, 16 bits, mono.
inline std::string const kFormat = chunk("fmt ", std::string("\x01\x00\x01\x00\x44\xAC\x00\x00\x88\x58\x01\x00\x02\x00\x10\x00", 16));
inline std::string const kCommon =
    aiffChunk("COMM", std::string("\x00\x01\x00\x00\x27\x11\x00\x10\x40\x0E\xAC\x44\x00\x00\x00\x00\x00\x00", 18));

inline std::string wav(std::string const& chunks) {
	return "RIFF" + le32(uint32_t(chunks.size() + 4)) + "WAVE" + chunks;
}
inline std::string aiff(std::string const& chunks, std::string const& type = "AIFF") {
	return "FORM" + be32(uint32_t(chunks.size() + 4)) + type + chunks;
}

} // namespace sample_files
