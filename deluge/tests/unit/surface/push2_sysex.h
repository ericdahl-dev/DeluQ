// The Push 2's own sysex messages (Push 2 doc, General Sysex Format): F0, Ableton's ID 00 21 1D, device 01, model 01,
// then the command ID and its arguments, then F7.
#pragma once
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <vector>

namespace surface {
constexpr uint8_t kSysexHeader[] = {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01};
constexpr uint8_t kEndOfSysex = 0xF7;

inline std::vector<uint8_t> sysex(std::initializer_list<uint8_t> idAndArguments) {
	std::vector<uint8_t> bytes(std::begin(kSysexHeader), std::end(kSysexHeader));
	bytes.insert(bytes.end(), idAndArguments);
	bytes.push_back(kEndOfSysex);
	return bytes;
}
} // namespace surface
