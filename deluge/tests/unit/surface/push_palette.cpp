#include "push_palette.h"
#include "push2_sysex.h"
#include "surface_mapping.h"
#include <algorithm>
#include <iterator>

namespace surface {
namespace {
static_assert(mapping::kLastDelugeEntry - mapping::kFirstDelugeEntry + 1 == PushPalette::kEntries);
constexpr uint8_t kSetEntry = 0x03; ///< + index, r g b w as the low 7 bits and the high bit each
constexpr uint8_t kGetEntry = 0x04; ///< + index; the reply is 0x04, index, r g b w as in Set
constexpr uint8_t kReapply = 0x05;

void setAll(PushPalette::Colors const& colors, PushPalette::Messages& out) {
	uint8_t entry = mapping::kFirstDelugeEntry;
	for (auto const& [r, g, b, w] : colors) {
		out.push_back(sysex({kSetEntry, entry++, uint8_t(r & 0x7F), uint8_t(r >> 7), uint8_t(g & 0x7F), uint8_t(g >> 7),
		                     uint8_t(b & 0x7F), uint8_t(b >> 7), uint8_t(w & 0x7F), uint8_t(w >> 7)}));
	}
	out.push_back(sysex({kReapply}));
}
} // namespace

int PushPalette::delugeEntries(Colors const& colors) {
	int count = 0;
	for (int i = 0; i < kEntries; i++) {
		auto const deluge = mapping::delugeEntryColor(uint8_t(mapping::kFirstDelugeEntry + i));
		auto const& c = colors[size_t(i)];
		count += c[0] == deluge.r && c[1] == deluge.g && c[2] == deluge.b;
	}
	return count;
}

PushPalette::PushPalette(std::optional<Colors> factory) {
	if (factory && delugeEntries(*factory) == 0) {
		factory_ = factory;
	}
}

void PushPalette::ask(Messages& out) const {
	out.push_back(sysex({kGetEntry, awaited_}));
}

void PushPalette::start(Messages& out) {
	awaited_ = mapping::kFirstDelugeEntry;
	retries_ = 0;
	gaveUp_ = false;
	set_ = false;
	ask(out);
}

bool PushPalette::fromPush(std::span<uint8_t const> m, Messages& out) {
	constexpr size_t kId = std::size(kSysexHeader);
	if (awaited_ == 0 || m.size() != kId + 11
	    || !std::equal(std::begin(kSysexHeader), std::end(kSysexHeader), m.begin()) || m.back() != kEndOfSysex
	    || m[kId] != kGetEntry || m[kId + 1] != awaited_) {
		return false;
	}
	for (size_t k = 0; k < 4; k++) {
		read_[size_t(awaited_ - mapping::kFirstDelugeEntry)][k] = uint8_t(m[kId + 2 + 2 * k] | m[kId + 3 + 2 * k] << 7);
	}
	retries_ = 0;
	if (awaited_ < mapping::kLastDelugeEntry) {
		awaited_++;
		ask(out);
		return false;
	}
	awaited_ = 0;
	delugeEntriesRead_ = delugeEntries(read_);
	if (!factory_) {
		if (delugeEntriesRead_ == 0) {
			factory_ = read_;
		}
		else if (delugeEntriesRead_ < (found_ ? delugeEntries(*found_) : kEntries)) {
			found_ = read_;
		}
	}
	Colors deluge = read_; // w as it was read: the white buttons' brightness
	for (int i = 0; i < kEntries; i++) {
		auto const c = mapping::delugeEntryColor(uint8_t(mapping::kFirstDelugeEntry + i));
		deluge[size_t(i)][0] = c.r;
		deluge[size_t(i)][1] = c.g;
		deluge[size_t(i)][2] = c.b;
	}
	setAll(deluge, out);
	set_ = true;
	return true;
}

bool PushPalette::retry(Messages& out) {
	if (awaited_ == 0) {
		return false;
	}
	if (retries_ >= kRetries) {
		awaited_ = 0; // a reply after this asks for nothing more
		gaveUp_ = true;
		return true;
	}
	retries_++;
	ask(out);
	return false;
}

void PushPalette::stop(Messages& out) {
	awaited_ = 0; // a reply after this asks for nothing more
	if (factory_) {
		setAll(*factory_, out); // even with nothing changed on this port: a killed run may have left DeluQ's colors
	}
	else if (set_ && found_) {
		setAll(*found_, out);
	}
	set_ = false;
}

} // namespace surface
