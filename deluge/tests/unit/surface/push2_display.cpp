#include "push2_display.h"
#include <algorithm>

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

bool isDisplayTransfer(std::span<uint8_t const> transfer) {
	return transfer.size() == kDisplayChunkBytes
	       || std::ranges::equal(transfer, std::span<uint8_t const>(kDisplayFrameHeader));
}

DisplayWriter::DisplayWriter(DisplaySink& sink, double repeatSeconds) : sink_(sink), repeatSeconds_(repeatSeconds) {
}

void DisplayWriter::show(std::span<uint8_t const> frame, double now) {
	if (frame.size() != kDisplayFrameBytes) {
		counts_.rejected++; // never sent; the last good frame stays
		return;
	}
	last_.assign(frame.begin(), frame.end());
	send(now);
}

std::optional<double> DisplayWriter::nextDue() const {
	if (last_.empty()) {
		return std::nullopt;
	}
	return lastTriedAt_ + (lastFailed_ ? std::min(repeatSeconds_, kRetrySeconds) : repeatSeconds_);
}

void DisplayWriter::tick(double now) {
	if (auto const due = nextDue(); due && now >= *due) {
		send(now);
	}
}

void DisplayWriter::send(double now) {
	lastTriedAt_ = now;
	auto const transfers = displayTransfers(last_);
	if (transfers.empty()) {
		return; // not a whole frame (show() keeps those out): nothing sent, nothing counted
	}
	for (auto const transfer : transfers) {
		if (!sink_.write(transfer)) {
			counts_.failed++;
			lastFailed_ = true;
			return; // the rest of this frame is dropped; the next starts with its header
		}
	}
	counts_.sent++;
	lastFailed_ = false;
}

DisplayWriter::Counts DisplayWriter::counts() const {
	return counts_;
}

} // namespace surface
