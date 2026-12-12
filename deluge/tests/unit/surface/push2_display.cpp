#include "push2_display.h"

namespace surface {

std::vector<std::span<uint8_t const>> displayTransfers(std::span<uint8_t const> frame) {
	if (frame.size() != kDisplayFrameBytes) {
		return {};
	}
	std::vector<std::span<uint8_t const>> transfers{std::span<uint8_t const>(kDisplayFrameHeader)};
	for (size_t offset = 0; offset < frame.size(); offset += kDisplayChunkBytes) {
		transfers.push_back(frame.subspan(offset, kDisplayChunkBytes));
	}
	return transfers;
}

} // namespace surface
