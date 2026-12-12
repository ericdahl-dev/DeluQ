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

DisplayWriter::DisplayWriter(DisplaySink& sink, double repeatSeconds) : sink_(sink), repeatSeconds_(repeatSeconds) {
}

void DisplayWriter::show(std::span<uint8_t const> frame, double now) {
	last_.assign(frame.begin(), frame.end());
	send(now);
}

void DisplayWriter::tick(double now) {
	if (!last_.empty() && now - lastSentAt_ >= repeatSeconds_) {
		send(now);
	}
}

void DisplayWriter::send(double now) {
	lastSentAt_ = now;
	for (auto const transfer : displayTransfers(last_)) {
		if (!sink_.write(transfer)) {
			counts_.failed++;
			return; // the rest of this frame is dropped; the next starts with its header
		}
	}
	counts_.sent++;
}

DisplayWriter::Counts DisplayWriter::counts() const {
	return counts_;
}

} // namespace surface
