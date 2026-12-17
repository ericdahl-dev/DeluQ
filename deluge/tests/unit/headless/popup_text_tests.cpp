// The snapshot's popup part on its own (popup_text.h): what a drawing thread reads of what the firmware's thread put.
// Needs no firmware: HeadlessTests runs it, and so does ThreadTests (../../threads), under ThreadSanitizer. What the
// firmware's popups put there is popup_display_tests.cpp.
#include "CppUTest/TestHarness.h"
#include "popup_text.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <string>
#include <thread>

using popup_text::Kind;
using popup_text::Slot;
using popup_text::State;

namespace {
State popupSaying(std::string_view text) {
	State state{.kind = Kind::popup};
	state.append(text);
	return state;
}
} // namespace

TEST_GROUP(PopupText){};

TEST(PopupText, ASlotNothingWasPutInSaysNoPopup) {
	Slot const slot;
	State const state = slot.read();
	CHECK(state.kind == Kind::none);
	STRCMP_EQUAL("", state.text.data());
}

TEST(PopupText, ReadsWhatWasPutLast) {
	Slot slot;
	slot.put(popupSaying("Tempo: 120"));
	State loud = popupSaying("Can't save");
	loud.type = 7;
	loud.persistent = true;
	slot.put(loud);
	State const state = slot.read();
	CHECK(state.kind == Kind::popup);
	CHECK_EQUAL(7, state.type);
	CHECK(state.persistent);
	CHECK_FALSE(state.truncated);
	STRCMP_EQUAL("Can't save", state.text.data());
}

// A reader redraws when changes moves on, so putting the same again must not move it.
TEST(PopupText, OnlyAChangeCountsAsOne) {
	Slot slot;
	slot.put(popupSaying("Swing: 50"));
	uint32_t const first = slot.read().changes;
	slot.put(popupSaying("Swing: 50"));
	CHECK_EQUAL(first, slot.read().changes);
	slot.put(popupSaying("Swing: 51"));
	CHECK(slot.read().changes != first);
}

// The field holds 127 bytes and the terminating zero.
TEST(PopupText, TextThatJustFitsIsWhole) {
	std::string const text(127, 'x');
	State const state = popupSaying(text);
	STRCMP_EQUAL(text.c_str(), state.text.data());
	CHECK_FALSE(state.truncated);
}

TEST(PopupText, TextLongerThanTheFieldIsCutAndSaysSo) {
	State const state = popupSaying(std::string(128, 'x'));
	STRCMP_EQUAL(std::string(127, 'x').c_str(), state.text.data());
	CHECK(state.truncated);
}

// Nothing is added after a cut: what follows would read as if it belonged there.
TEST(PopupText, NothingFollowsACut) {
	State state = popupSaying(std::string(126, 'x') + "é");
	state.append("y");
	STRCMP_EQUAL(std::string(126, 'x').c_str(), state.text.data());
	CHECK(state.truncated);
}

// A cut never leaves part of a character: a file's name can hold any UTF-8.
TEST(PopupText, TheCutFallsBetweenCharacters) {
	std::string const euros = std::string(125, 'x') + "€"; // 3 bytes, of which 2 would fit
	State const state = popupSaying(euros);
	STRCMP_EQUAL(std::string(125, 'x').c_str(), state.text.data());
	CHECK(state.truncated);
}

// The Push's screen thread and the HDMI writer both read while the firmware's thread writes: each reads whole states
// only, never half of one and half of another, and never an older one than it read before.
TEST(PopupText, TwoReadersGetWholeStatesWhileTheFirmwareWrites) {
	constexpr int kPuts = 100'000;
	Slot slot;
	std::atomic<bool> done{false};
	std::atomic<int> reading{0};
	struct Seen {
		int reads = 0;
		int torn = 0;
		int older = 0;
		uint32_t newest = 0;
	};
	std::array<Seen, 2> seen;
	auto reader = [&](Seen& mine) {
		for (bool last = false; !last;) {
			last = done.load(std::memory_order_acquire); // then one read more: the last state put
			State const state = slot.read();
			// Every byte of a state's text is the same letter, told by its type.
			std::string_view const text = state.text.data();
			bool const whole =
			    state.changes == 0
			    || (text.size() == 100 && std::all_of(text.begin(), text.end(), [&](char c) { return c == state.type; }));
			mine.torn += whole ? 0 : 1;
			mine.older += state.changes < mine.newest ? 1 : 0;
			mine.newest = state.changes;
			mine.reads++;
			if (mine.reads == 1) {
				reading++; // the writer waits for this, so each reads before the first state and after the last
			}
		}
	};
	std::thread screen(reader, std::ref(seen[0]));
	std::thread hdmi(reader, std::ref(seen[1]));
	while (reading.load() < 2) {}
	for (int i = 0; i < kPuts; i++) {
		char const letter = static_cast<char>('a' + i % 26);
		State state = popupSaying(std::string(100, letter));
		state.type = letter;
		slot.put(state);
	}
	done.store(true, std::memory_order_release);
	screen.join();
	hdmi.join();
	for (Seen const& each : seen) {
		CHECK(each.reads > 1);
		CHECK_EQUAL(0, each.torn);
		CHECK_EQUAL(0, each.older);
		CHECK_EQUAL(uint32_t{kPuts}, each.newest); // each put was a change
	}
}
