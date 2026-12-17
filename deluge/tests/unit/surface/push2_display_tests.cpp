// The Push 2 display's wire format (push2_display.h): what goes to the display's bulk endpoint for each frame.
//
// Source for the expected values: Ableton's "Push 2 MIDI and Display Interface Manual" ("the Push 2 doc"), Display
// Interface Protocol, and spike 01's push2_display_test.py, which drew color bars on the Push 2 from the UNO Q.
#include "CppUTest/TestHarness.h"
#include "display_pin.h"
#include "push2_display.h"
#include <algorithm>
#include <vector>

using surface::displayTransfers;

TEST_GROUP(SurfaceDisplayWire){};

// Push 2 doc: "the following fixed message of 16 bytes: { 0xFF, 0xCC, 0xAA, 0x88, 0x00 x 12 }", then 160 lines of 2048
// bytes, "typically sent using larger buffers, for example of 16kbytes each" (spike 01: CHUNK = 16384): 327,680 bytes
// is 20 chunks. A blank OLED image's frame is all mask (E7 F3 E7 FF repeating, displayFrame()): the chunks carry it as
// it is, so the mask is applied once, not again (twice would give zeros).
TEST(SurfaceDisplayWire, AFrameIsTheHeaderThenTwentyChunksOf16KBAsGiven) {
	uint8_t const blank[768] = {};
	auto const frame = surface::displayFrame(blank);

	auto const transfers = displayTransfers(frame);

	CHECK_EQUAL(21, transfers.size());
	std::vector<uint8_t> const header(transfers[0].begin(), transfers[0].end());
	CHECK((std::vector<uint8_t>{0xFF, 0xCC, 0xAA, 0x88, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}) == header);
	size_t total = 0;
	for (size_t i = 1; i < transfers.size(); i++) {
		CHECK_EQUAL(16384, transfers[i].size());
		total += transfers[i].size();
	}
	CHECK_EQUAL(327680, total);
	std::vector<uint8_t> const sent = [&] {
		std::vector<uint8_t> all;
		for (size_t i = 1; i < transfers.size(); i++) {
			all.insert(all.end(), transfers[i].begin(), transfers[i].end());
		}
		return all;
	}();
	CHECK(frame == sent);
	uint8_t const mask[4] = {0xE7, 0xF3, 0xE7, 0xFF};
	for (size_t i = 0; i < sent.size(); i++) {
		if (sent[i] != mask[i % 4]) {
			FAIL("a blank frame's byte is not the mask: masked twice, or not at all");
		}
	}
}

// Push 2 doc: "All other header formats or data message sizes are reserved ... may compromise the device function". A
// frame of any other size is never sent, not even its header.
TEST(SurfaceDisplayWire, AFrameOfAnyOtherSizeSendsNothing) {
	std::vector<uint8_t> const short_(327680 - 1, 0);
	std::vector<uint8_t> const long_(327680 + 16384, 0);

	CHECK_EQUAL(0, displayTransfers(short_).size());
	CHECK_EQUAL(0, displayTransfers(long_).size());
	CHECK_EQUAL(0, displayTransfers({}).size());
}

namespace {
// A display sink that records each transfer; the write numbered failAt (from 0) fails, if set.
class RecordingSink : public surface::DisplaySink {
public:
	bool write(std::span<uint8_t const> transfer) override {
		bool const ok = int(transfers.size()) != failAt;
		transfers.emplace_back(transfer.begin(), transfer.end());
		return ok;
	}
	std::vector<std::vector<uint8_t>> transfers;
	int failAt = -1;
};

bool isHeader(std::vector<uint8_t> const& transfer) {
	return transfer == std::vector<uint8_t>{0xFF, 0xCC, 0xAA, 0x88, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
}

std::vector<uint8_t> frameWithPixelAt(int x) {
	uint8_t oled[768] = {};
	oled[x] = 0x01;
	return surface::displayFrame(oled);
}
} // namespace

TEST_GROUP(SurfaceDisplayWriter){};

// A frame shown goes to the display at once: the header, then the frame's 20 chunks.
TEST(SurfaceDisplayWriter, AFrameShownIsSentWhole) {
	RecordingSink sink;
	surface::DisplayWriter writer(sink);
	auto const frame = frameWithPixelAt(0);

	writer.show(frame, 0.0);

	CHECK_EQUAL(21, sink.transfers.size());
	CHECK(isHeader(sink.transfers[0]));
	std::vector<uint8_t> sent;
	for (size_t i = 1; i < sink.transfers.size(); i++) {
		sent.insert(sent.end(), sink.transfers[i].begin(), sink.transfers[i].end());
	}
	CHECK(frame == sent);
}

// The bytes sent for an image, header and all, are those the documented format gives (display_pin.h).
TEST(SurfaceDisplayWriter, TheBytesSentForAnImageAreTheDocumentedOnes) {
	display_pin::HashingSink sink;
	surface::DisplayWriter writer(sink);
	for (auto const& pin : display_pin::pins()) {
		writer.show(surface::displayFrame(pin.image), 0.0);
		CHECK_TEXT(sink.frames().back() == pin.wire, pin.name);
	}
	CHECK_EQUAL(3, sink.frames().size());
	CHECK_EQUAL(0, sink.misplaced());
}

// A frame drawn on again holds the new image only, byte for byte: nothing of the last one shows through.
TEST(SurfaceDisplayWire, AFrameDrawnOnAgainHoldsOnlyTheNewImage) {
	surface::DisplayFrame frame;
	frame.draw(display_pin::noise());
	frame.draw(display_pin::filled(0x00));
	CHECK(std::ranges::equal(surface::displayFrame(display_pin::filled(0x00)), frame.bytes()));
}

// A write that fails mid-frame ends that frame: none of its other chunks are sent, and the next frame starts with a
// fresh header, so the display never sees a partial frame followed by more pixel data.
TEST(SurfaceDisplayWriter, AFailedWriteEndsTheFrameAndTheNextStartsWithAHeader) {
	RecordingSink sink;
	sink.failAt = 5; // the header and chunks 1-4 go, chunk 5 fails
	surface::DisplayWriter writer(sink);

	writer.show(frameWithPixelAt(0), 0.0);
	CHECK_EQUAL(6, sink.transfers.size());

	writer.show(frameWithPixelAt(1), 0.1);
	CHECK_EQUAL(6 + 21, sink.transfers.size());
	CHECK(isHeader(sink.transfers[6]));
}

// Push 2 doc, Frame Buffering: "Frames are double-buffered and repeated if the next frame does not arrive in time. If
// no frame arrives within 2 seconds, the display is turned black." The firmware queues a frame only when its OLED
// changes, so the last one is sent again once a second while nothing new comes, and the image stays up.
TEST(SurfaceDisplayWriter, TheLastFrameIsSentAgainAfterASecondWithNoNewOne) {
	RecordingSink sink;
	surface::DisplayWriter writer(sink);
	auto const frame = frameWithPixelAt(0);
	writer.show(frame, 10.0);

	writer.tick(10.5);
	CHECK_EQUAL(21, sink.transfers.size());

	writer.tick(11.0);
	CHECK_EQUAL(42, sink.transfers.size());
	CHECK(isHeader(sink.transfers[21]));
	CHECK(sink.transfers[22] == sink.transfers[1]);
	CHECK(sink.transfers[41] == sink.transfers[20]);

	writer.tick(11.5);
	CHECK_EQUAL(42, sink.transfers.size());
}

// Before any frame there's nothing to send again.
TEST(SurfaceDisplayWriter, NothingIsSentBeforeTheFirstFrame) {
	RecordingSink sink;
	surface::DisplayWriter writer(sink);

	writer.tick(0.0);
	writer.tick(5.0);

	CHECK_EQUAL(0, sink.transfers.size());
}

// The writer counts the frames that went whole and those that failed part way, repeats included: the frame rate the
// display actually got.
TEST(SurfaceDisplayWriter, CountsFramesSentWholeAndFramesThatFailed) {
	RecordingSink sink;
	sink.failAt = 21 + 3; // the second frame fails at its third chunk
	surface::DisplayWriter writer(sink);

	writer.show(frameWithPixelAt(0), 0.0);
	writer.show(frameWithPixelAt(1), 0.1);
	writer.tick(1.1);

	CHECK_EQUAL(2, writer.counts().sent);
	CHECK_EQUAL(1, writer.counts().failed);
}

// The repeat interval can be shorter than a second, to send the last frame again at a steady rate (a run that loads the
// USB as a busy display would).
TEST(SurfaceDisplayWriter, AShorterRepeatIntervalSendsTheLastFrameAgainSooner) {
	RecordingSink sink;
	surface::DisplayWriter writer(sink, 0.1);
	writer.show(frameWithPixelAt(0), 0.0);

	writer.tick(0.05);
	CHECK_EQUAL(1, writer.counts().sent);
	writer.tick(0.1);
	CHECK_EQUAL(2, writer.counts().sent);
}

// A frame shown that isn't a whole display frame is rejected: nothing of it is sent, not even a header, and it doesn't
// replace the last good frame, which the keep-alive goes on sending.
TEST(SurfaceDisplayWriter, AWrongSizeFrameIsRejectedAndTheLastGoodOneIsKept) {
	RecordingSink sink;
	surface::DisplayWriter writer(sink);
	auto const good = frameWithPixelAt(0);
	std::vector<uint8_t> const short_(327680 - 2048, 0);

	writer.show(good, 0.0);
	writer.show(short_, 0.5);
	CHECK_EQUAL(21, sink.transfers.size());

	writer.tick(1.0);
	CHECK_EQUAL(42, sink.transfers.size());
	CHECK(isHeader(sink.transfers[21]));
	CHECK(sink.transfers[22] == sink.transfers[1]);
	CHECK_EQUAL(2, writer.counts().sent);
	CHECK_EQUAL(1, writer.counts().rejected);
}

// A failure on the header itself sends none of the frame's chunks.
TEST(SurfaceDisplayWriter, AFailedHeaderSendsNoneOfTheFrame) {
	RecordingSink sink;
	sink.failAt = 0;
	surface::DisplayWriter writer(sink);

	writer.show(frameWithPixelAt(0), 0.0);

	CHECK_EQUAL(1, sink.transfers.size());
	CHECK_EQUAL(0, writer.counts().sent);
	CHECK_EQUAL(1, writer.counts().failed);
}

// After a failed frame the last frame is tried again sooner than the keep-alive (within kRetrySeconds, 0.25 s), so a
// passing USB hiccup doesn't leave the display waiting a second or blacking out.
TEST(SurfaceDisplayWriter, AFailedFrameIsTriedAgainAfterAQuarterSecond) {
	RecordingSink sink;
	sink.failAt = 3;
	surface::DisplayWriter writer(sink);
	writer.show(frameWithPixelAt(0), 0.0);
	CHECK_EQUAL(1, writer.counts().failed);

	writer.tick(0.2);
	CHECK_EQUAL(0, writer.counts().sent);
	writer.tick(0.25);
	CHECK_EQUAL(1, writer.counts().sent);
	CHECK(isHeader(sink.transfers[4]));

	writer.tick(1.0); // the keep-alive counts from the frame that went, at 0.25
	CHECK_EQUAL(1, writer.counts().sent);
	writer.tick(1.25);
	CHECK_EQUAL(2, writer.counts().sent);
}

// When the writer next has something to send, for a thread that sleeps until then: nothing before the first frame, the
// repeat interval after a frame that went, and the sooner retry after one that failed. A tick at that time sends.
TEST(SurfaceDisplayWriter, SaysWhenItNextHasSomethingToSend) {
	RecordingSink sink;
	sink.failAt = 21 + 3; // the second frame fails at its third chunk
	surface::DisplayWriter writer(sink);
	CHECK_FALSE(writer.nextDue().has_value());

	writer.show(frameWithPixelAt(0), 10.0);
	CHECK_EQUAL(11.0, writer.nextDue().value_or(0));

	writer.show(frameWithPixelAt(1), 10.5);
	CHECK_EQUAL(1, writer.counts().failed);
	CHECK_EQUAL(10.75, writer.nextDue().value_or(0));

	writer.tick(10.75);
	CHECK_EQUAL(2, writer.counts().sent);
	CHECK_EQUAL(11.75, writer.nextDue().value_or(0));
}

// Push 2 doc: "All other header formats or data message sizes are reserved". The device's sink refuses any transfer
// that isn't the exact header or a 16 KB chunk.
TEST(SurfaceDisplayWire, OnlyTheHeaderAnd16KBChunksAreDisplayTransfers) {
	std::vector<uint8_t> const header{0xFF, 0xCC, 0xAA, 0x88, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	std::vector<uint8_t> otherHeader = header;
	otherHeader[4] = 0x01;
	std::vector<uint8_t> const chunk(16384, 0xE7);

	CHECK(surface::isDisplayTransfer(header));
	CHECK(surface::isDisplayTransfer(chunk));
	CHECK_FALSE(surface::isDisplayTransfer(otherHeader));
	CHECK_FALSE(surface::isDisplayTransfer(std::vector<uint8_t>(512, 0)));
	CHECK_FALSE(surface::isDisplayTransfer(std::vector<uint8_t>(16384 + 1, 0)));
	CHECK_FALSE(surface::isDisplayTransfer({}));
}
