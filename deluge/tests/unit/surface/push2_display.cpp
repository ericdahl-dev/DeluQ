#include "push2_display.h"
#include <algorithm>

namespace surface {

std::array<std::span<uint8_t const>, kDisplayTransfers>
displayTransfers(std::span<uint8_t const, kDisplayFrameBytes> frame) {
	std::array<std::span<uint8_t const>, kDisplayTransfers> transfers{kDisplayFrameHeader};
	for (size_t i = 1; i < transfers.size(); i++) {
		transfers[i] = frame.subspan((i - 1) * kDisplayChunkBytes, kDisplayChunkBytes);
	}
	return transfers;
}

bool isDisplayTransfer(std::span<uint8_t const> transfer) {
	return transfer.size() == kDisplayChunkBytes
	       || std::ranges::equal(transfer, std::span<uint8_t const>(kDisplayFrameHeader));
}

DisplayWriter::DisplayWriter(DisplaySink& sink, double repeatSeconds) : sink_(sink), repeatSeconds_(repeatSeconds) {
}

void DisplayWriter::show(OledImage oledImage, double now) {
	frame_.draw(oledImage);
	shown_ = true;
	send(now);
}

void DisplayWriter::show(std::span<uint16_t const, size_t(kDisplayWidth) * kDisplayHeight> rgb565, double now) {
	frame_.draw(rgb565);
	shown_ = true;
	send(now);
}

std::optional<double> DisplayWriter::nextDue() const {
	if (!shown_) {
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
	for (auto const transfer : displayTransfers(frame_.bytes())) {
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
