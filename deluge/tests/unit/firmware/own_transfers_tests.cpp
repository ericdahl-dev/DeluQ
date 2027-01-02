// The firmware's own reads and writes of the card on a thread of their own (own_transfers.h): whatever that thread does, and
// wherever it is put off its core, the firmware's thread comes back to run the audio routine. Shared by HeadlessTests and
// ThreadTests (ThreadSanitizer).
#include "CppUTest/TestHarness.h"
#include "own_transfers.h"
#include <array>
#include <atomic>
#include <chrono>
#include <thread>

namespace {
using host_card::OwnTransfers;
using host_card::Transfer;
using Step = OwnTransfers::Step;

/// Holds the calling thread until this is true. The limit only ends a run that fails: whether it came true in time.
template <typename Condition>
bool heldUntil(Condition condition) {
	auto const limit = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!condition()) {
		if (std::chrono::steady_clock::now() > limit) {
			return false;
		}
		std::this_thread::yield();
	}
	return true;
}
/// A read that fills its buffer with the low 8 bits of its place on the card, and fails at an odd one.
bool readPlace(Transfer const& transfer) {
	for (size_t i = 0; i < transfer.size; i++) {
		transfer.bytes[i] = static_cast<unsigned char>(transfer.at);
	}
	return transfer.at % 2 == 0;
}
} // namespace

TEST_GROUP(OwnTransfers) {
	std::atomic<int> looks{0}; // ended()'s returns
	std::atomic<bool> inTime{false};
	std::array<unsigned char, 64> bytes{};

	void ask(OwnTransfers& transfers, int at) {
		transfers.start({.kind = Transfer::Kind::read, .at = at, .bytes = bytes.data(), .size = bytes.size()});
	}
	void waitFor(OwnTransfers& transfers) {
		while (!transfers.ended()) {
			looks++;
		}
	}
	/// The thread is held at this step until the firmware's has looked 20 times whether the transfer has ended.
	void holdAt(Step where) {
		OwnTransfers transfers(&readPlace, {});
		transfers.setWatch([this, where](Step step) {
			if (step == where) {
				inTime = heldUntil([this] { return looks >= 20; });
			}
		});
		ask(transfers, 4);
		waitFor(transfers);
		CHECK_TRUE_TEXT(inTime, "the firmware's thread waited for the held one");
		CHECK(transfers.ok());
		BYTES_EQUAL(4, bytes.back());
	}
};

TEST(OwnTransfers, TheFirmwareGoesOnWhileATransferIsHeld) {
	holdAt(Step::taken);
}

// Between two looks the firmware's thread sleeps, and doesn't spin: as a real-time one it would keep others off its core. Half
// of the time it may sleep is asked for; a busy machine only makes it more.
TEST(OwnTransfers, TheFirmwareSleepsBetweenTwoLooks) {
	auto const from = std::chrono::steady_clock::now();
	holdAt(Step::taken);
	CHECK(std::chrono::steady_clock::now() - from >= looks.load() * OwnTransfers::kBetweenAudio / 2);
}

// Done, but the thread is put off its core before it has said so.
TEST(OwnTransfers, TheFirmwareGoesOnWhileTheEndIsHeld) {
	holdAt(Step::done);
}

// It has said so, and is put off its core before it has woken the firmware's thread: that one sees the end by itself, and
// asks for the next transfer, which isn't lost.
TEST(OwnTransfers, TheNextTransferIsAskedForWhileTheWakeUpIsHeld) {
	OwnTransfers transfers(&readPlace, {});
	std::atomic<bool> askedAgain{false};
	std::atomic<int> told{0};
	transfers.setWatch([&](Step step) {
		if (step == Step::told && told++ == 0) {
			inTime = heldUntil([&] { return askedAgain.load(); });
		}
	});
	ask(transfers, 4);
	waitFor(transfers);
	CHECK(transfers.ok());
	BYTES_EQUAL(4, bytes.back());
	ask(transfers, 6);
	askedAgain = true;
	waitFor(transfers);
	CHECK_TRUE_TEXT(inTime, "the firmware's thread waited for the held one");
	CHECK(transfers.ok());
	BYTES_EQUAL(6, bytes.back());
}

// One after another with nothing between: none is lost, done twice or mixed up with the one before, and each one's bytes
// and result are there once it has ended.
TEST(OwnTransfers, EachOfManyEndsWithItsOwnBytesAndResult) {
	std::atomic<int> runs{0};
	OwnTransfers transfers([&](Transfer const& transfer) { runs++; return readPlace(transfer); }, {});
	for (int at = 0; at < 20000; at++) {
		ask(transfers, at);
		waitFor(transfers);
		CHECK_EQUAL(at % 2 == 0, transfers.ok());
		BYTES_EQUAL(at & 0xFF, bytes.front());
		BYTES_EQUAL(at & 0xFF, bytes.back());
	}
	CHECK_EQUAL(20000, runs);
}
