/* SPDX-License-Identifier: GPL-3.0-or-later */
// An engine for tests only: silent, with eighteen settings on three pages (eight, eight and two), as a drum engine
// with more to set than DRUM would have them. It proves that the seam and its hosts take their pages from the engine
// (hosted_engine.h, "Settings"): nothing in them knows DRUM's two. Put into a Sound with Slot::adoptForTest().
#pragma once

#include "control_text.h"
#include "hosted_engine.h"

namespace hosted {

class SettingsTestEngine final : public Engine {
public:
	static constexpr int32_t kPages = 3;
	/// How many pages it says it has: more than a host shows, to see the host stop at its own limit.
	int32_t says = kPages;

	[[nodiscard]] int32_t settingPages() const override { return says; }
	[[nodiscard]] const char* settingPageName(int32_t page) const override {
		constexpr const char* kNames[kPages] = {"TONE", "NOISE", "TRIM"};
		return page >= 0 && page < kPages ? kNames[page] : "";
	}
	[[nodiscard]] SettingInfo settingInfo(int32_t page, int32_t slot) const override {
		constexpr const char* kNames[kPages][kSettingsAPage] = {
		    {"T1", "T2", "T3", "T4", "T5", "T6", "T7", "T8"},
		    {"N1", "N2", "N3", "N4", "N5", "N6", "N7", "N8"},
		    {"FINE", "", "", "", "", "", "", "LEVEL"}};
		if (!has(page, slot)) {
			return {"", 0, -1, false};
		}
		// one stepped, one with a center, the rest plain
		return {kNames[page][slot], slot == 0 && page < 2 ? 3 : 128, page == 2 && slot == 0 ? 64 : -1, slot == 0 && page < 2};
	}
	[[nodiscard]] int32_t setting(int32_t page, int32_t slot) const override { return has(page, slot) ? values_[page][slot] : 0; }
	void setSetting(int32_t page, int32_t slot, int32_t value) override {
		if (has(page, slot)) {
			const int32_t top = settingInfo(page, slot).values - 1;
			values_[page][slot] = static_cast<uint8_t>(value < 0 ? 0 : (value > top ? top : value));
		}
	}
	void settingText(int32_t page, int32_t slot, int32_t value, std::span<char> text) const override {
		if (has(page, slot)) {
			text::print(text, "%ld.%ld", page + 1L, static_cast<long>(value));
		}
		else if (!text.empty()) {
			text[0] = 0;
		}
	}

	void noteOn(int32_t, int32_t) override {}
	void noteOff(int32_t) override {}
	void allNotesOff() override {}
	void allSoundOff() override {}
	void sustainPedal(bool) override {}
	void pitchBend(int32_t) override {}
	[[nodiscard]] int32_t paramCount() const override { return 0; }
	void setParam(int32_t, int32_t) override {}
	[[nodiscard]] int32_t param(int32_t) const override { return 0; }
	void renderAdd(int32_t*, size_t) override {}
	[[nodiscard]] bool sounding() const override { return false; }
	[[nodiscard]] int32_t voiceLimit() const override { return 1; }
	[[nodiscard]] size_t maxRecordBytes() const override { return 1; }
	size_t save(std::span<uint8_t>) const override { return 0; }
	bool load(std::span<const uint8_t>) override { return false; }
	[[nodiscard]] int32_t soundRevision() const override { return 1; }
	[[nodiscard]] const char* name() const override { return "TEST"; }

private:
	[[nodiscard]] static bool has(int32_t page, int32_t slot) {
		return page >= 0 && page < kPages && slot >= 0 && slot < kSettingsAPage && (page < 2 || slot == 0 || slot == 7);
	}
	uint8_t values_[kPages][kSettingsAPage] = {{1, 10, 20, 30, 40, 50, 60, 70}, {2, 11, 21, 31, 41, 51, 61, 71}, {64, 0, 0, 0, 0, 0, 0, 96}};
};

} // namespace hosted
