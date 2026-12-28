// Pads over the PIC link (pic_pads.h) in simulated time: when the firmware takes those that arrive together, and what
// keeps its distance. The PIC's bytes from a test peer, the firmware's scheduler with its own buttons-and-pads task and
// note repeat's, a clip's view, whose audition column (the Push 2's scene buttons) is a chord of eight pads.
#include "CppUTest/TestHarness.h"
#include "card_by_hand.h"
#include "extern.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "hid/matrix/matrix_driver.h"
#include "note_repeat_engine.h"
#include "pic_pads.h"
#include "sampled_song.h"
#include "serial_test_peer.h"
#include "simulated_time.h"
#include <array>
#include <optional>
#include <vector>

using serial_ports::PicEvent;

namespace {
constexpr int kAudition = 17; ///< The audition column's x
constexpr uint8_t kNextIsRelease = 252;
constexpr int kNever = -1;
/// Pad::toChar() (pad.cpp): 9 * y + x / 2, and 72 more for an odd x.
constexpr uint8_t audition(int y) {
	return uint8_t(9 * y + kAudition / 2 + 72);
}
uint8_t shift() {
	return uint8_t(deluge::hid::button::SHIFT);
}
bool isDown(int y) {
	return matrixDriver.isPadPressed(kAudition, y);
}
} // namespace

TEST_GROUP(PicPads) {
	std::optional<CardByHand> card;
	std::optional<SimulatedTime> time;
	std::optional<serial_ports::Plug> pic;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		sampled_song::mountTheCard();
		std::string text = sampled_song::SongFile().synth("type=\"square\"", "", "").text();
		std::string const clip = "<instrumentClip ";
		text.insert(text.find(clip) + clip.size(), "beingEdited=\"1\" ");
		sampled_song::writeCardFile("SONGS/DELUQTST.XML", text.data(), text.size());
		sampled_song::loadSong("SONGS/DELUQTST.XML");
		card.emplace();
		time.emplace([this] { card->takePeriod(); });
		pic.emplace(serial_ports::Item::pic);
		note_repeat::install();
		time->run(0.1);
	}
	void teardown() override {
		if (!pic) {
			return;
		}
		sdRoutineLock = false;
		time->run(0.05);
		if (Buttons::isButtonPressed(deluge::hid::button::SHIFT)) {
			serial_test_peer::release(*pic, shift());
		}
		for (int y = 0; y < 8; y++) {
			if (isDown(y)) {
				serial_test_peer::release(*pic, audition(y));
			}
		}
		time->run(0.2);
		note_repeat::uninstall();
		pic.reset();
		time.reset();
		card.reset();
		sampled_song::loadSong(sampled_song::SongFile()); // the song view again, for the tests after
	}
	void send(std::vector<uint8_t> const& bytes) { CHECK_EQUAL(bytes.size(), pic->exchange(bytes, {}).queued); }
	/// Runs on until this is so, a tenth of a millisecond at a time: after how many of them, or kNever within 100 ms.
	template <typename Condition>
	int until(Condition&& condition) {
		for (int tenths = 0; tenths < 1000; tenths++) {
			if (condition()) {
				return tenths;
			}
			time->run(0.0001);
		}
		return kNever;
	}
	static int downNow() {
		int n = 0;
		for (int y = 0; y < 8; y++) {
			n += isDown(y) ? 1 : 0;
		}
		return n;
	}
};

// One byte every 5 ms, as the firmware's task alone has it, would be 35 ms and more.
TEST(PicPads, AChordOfEightPadsIsTakenWithinThreeMilliseconds) {
	if (!pic) {
		return;
	}
	send({audition(0), audition(1), audition(2), audition(3), audition(4), audition(5), audition(6), audition(7)});
	int const took = until([] { return downNow() == 8; });
	CHECK(took != kNever && took <= 30);
	// And let go together
	time->run(0.02);
	for (int y = 0; y < 8; y++) {
		serial_test_peer::release(*pic, audition(y));
	}
	int const letGo = until([] { return downNow() == 0; });
	CHECK(letGo != kNever && letGo <= 30);
}

TEST(PicPads, ATapThatArrivesAllAtOnceIsHeldForFiveMilliseconds) {
	if (!pic) {
		return;
	}
	send({audition(2), kNextIsRelease, audition(2)});
	CHECK(until([] { return isDown(2); }) <= 15);
	int const held = until([] { return !isDown(2); });
	CHECK(held >= 45 && held <= 110);
}

// Shift, then a pad: the pad comes after Shift is down, by as long as it did when every byte had a run of its own.
TEST(PicPads, APadAfterAButtonWaitsAsItDid) {
	if (!pic) {
		return;
	}
	send({shift(), audition(1), audition(3)});
	CHECK(until([] { return Buttons::isButtonPressed(deluge::hid::button::SHIFT); }) != kNever);
	CHECK_EQUAL(0, downNow());
	int const first = until([] { return isDown(1); });
	CHECK(first >= 40 && first <= 70);
	CHECK(until([] { return isDown(3); }) <= 15); // at once, or in the next run if the firmware's own task took the first
}

// Nothing overtakes a button: a pad on each side of it stays there. Watched a tenth of a millisecond at a time, each
// is first seen down (or, Shift's release, up) at its own time, in the order the bytes were sent. The first pad and the
// Shift may be seen in the same tenth: the firmware's own task, which takes the Shift, and the pad run, which takes the
// pad, are two tasks whose turns are in a phase to each other that the tests before this one leave as they like (an
// order of the tests that came to this with the two due at once failed it), and the pad was sent first. Between a
// button and a pad that follows it there are five milliseconds, whatever the phase.
TEST(PicPads, PadsAndButtonsKeepTheirOrder) {
	if (!pic) {
		return;
	}
	send({audition(1), shift(), audition(3), kNextIsRelease, shift(), audition(5)});
	auto const shiftDown = [] { return Buttons::isButtonPressed(deluge::hid::button::SHIFT); };
	int firstPad = kNever;
	int shiftOn = kNever;
	int secondPad = kNever;
	int shiftOff = kNever;
	int lastPad = kNever;
	for (int tenths = 0; tenths < 1000; tenths++) {
		auto const first = [&](int& when, bool seen) { when = when == kNever && seen ? tenths : when; };
		first(firstPad, isDown(1));
		first(shiftOn, shiftDown());
		first(secondPad, isDown(3));
		first(shiftOff, shiftOn != kNever && !shiftDown());
		first(lastPad, isDown(5));
		if (lastPad != kNever) {
			break;
		}
		time->run(0.0001);
	}
	CHECK(firstPad != kNever);
	CHECK(shiftOn != kNever);
	CHECK(firstPad <= shiftOn);
	CHECK(secondPad != kNever);
	CHECK(secondPad > shiftOn);
	CHECK(shiftOff != kNever);
	CHECK(secondPad < shiftOff);
	CHECK(lastPad != kNever);
	CHECK(lastPad > shiftOff);
}

// What the firmware is to read next, and what it has read, a byte at a time, one put back too.
TEST(PicPads, TheSerialPortSaysWhatTheNextEventIs) {
	if (!pic) {
		return;
	}
	note_repeat::uninstall(); // read here, by hand
	auto const read = [] {
		char byte = 0;
		CHECK(uartGetChar(UART_ITEM_PIC, &byte) != 0);
		return uint8_t(byte);
	};
	uint32_t const before = serial_ports::picTaken().count;
	CHECK(serial_ports::picNext() == PicEvent::none);
	send({audition(0), kNextIsRelease, audition(0), shift(), kNextIsRelease});
	CHECK(serial_ports::picNext() == PicEvent::padPress);
	read();
	CHECK(serial_ports::picNext() == PicEvent::padRelease);
	read(); // the release's first half
	CHECK_EQUAL(before + 1, serial_ports::picTaken().count);
	CHECK(serial_ports::picNext() == PicEvent::padRelease);
	read();
	CHECK_EQUAL(before + 2, serial_ports::picTaken().count);
	CHECK(serial_ports::picTaken().last == PicEvent::padRelease);
	uartPutCharBack(UART_ITEM_PIC);
	CHECK_EQUAL(before + 1, serial_ports::picTaken().count);
	CHECK(serial_ports::picNext() == PicEvent::padRelease); // still a release
	CHECK_EQUAL(audition(0), read());
	CHECK(serial_ports::picNext() == PicEvent::other);
	read();
	CHECK(serial_ports::picNext() == PicEvent::none); // half a release
	send({audition(4)});
	CHECK(serial_ports::picNext() == PicEvent::padRelease);
	read();
	read();
}
