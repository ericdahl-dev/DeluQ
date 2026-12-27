// The sound card (../unit/firmware/host_audio_alsa.cpp) against a stand-in for ALSA (fake_alsa.h): the calls it makes,
// in order, from start() to stop(), what it says when a card won't open, and which of several cards it plays to. Under ThreadSanitizer, like every test here.
#include "CppUTest/TestHarness.h"
#include "fake_alsa.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "host_audio.h"
#include "master_record.h"
#include "sound_card_keeper.h"
#include "track_ring.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <unistd.h>
#include <vector>
extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace {
using Calls = std::vector<std::string>;
/// The calls from the player's start on.
Calls playing() {
	auto const& all = fake_alsa::calls();
	for (size_t i = 0; i < all.size(); i++) {
		if (all[i] == "params") {
			return {all.begin() + (long)i + 1, all.end()};
		}
	}
	return {};
}
std::string joined(Calls const& calls) {
	std::string text;
	for (auto const& call : calls) {
		text += call + "; ";
	}
	return text;
}
/// What work prints on this stream.
template <typename Work>
std::string printed(std::FILE* stream, Work work) {
	std::fflush(stream);
	int const fd = fileno(stream);
	int const before = dup(fd);
	std::FILE* const file = std::tmpfile();
	dup2(fileno(file), fd);
	work();
	std::fflush(stream);
	dup2(before, fd);
	close(before);
	std::string text(4096, '\0');
	std::rewind(file);
	text.resize(std::fread(text.data(), 1, text.size(), file));
	std::fclose(file);
	return text;
}
void untilLost() {
	while (!host_audio::lost()) {
		usleep(200);
	}
}
} // namespace

TEST_GROUP(AlsaCard) {
	void teardown() override { host_audio::stop(); }
};

// The card as it is opened, and the line the engine's log has always had for it.
TEST(AlsaCard, ItOpensTheCardInTheRingsPeriodsAndSaysSo) {
	fake_alsa::start({.writes = {32}});
	bool started = false;
	std::string const line = printed(stdout, [&] { started = host_audio::start("hw:TEST"); });
	CHECK(started);
	untilLost();
	host_audio::stop();
	STRCMP_EQUAL("host_audio: hw:TEST at 44100 Hz, DMA period 32 frames, card buffer 128 frames, TX ring 128 frames\n",
	             line.c_str());
	std::string const calls = joined(fake_alsa::calls());
	STRCMP_CONTAINS("open hw:TEST playback 0; interleaved; S32_LE; channels 4; rate 44100; period 32; buffer 128; params; ",
	                calls.c_str());
}

// Another buffer asked for (DELUQ_CARD_FRAMES): the card is opened with it, and says what it got. None with no card.
TEST(AlsaCard, ItsBufferIsWhatWasAskedFor) {
	fake_alsa::start({.writes = {32}});
	host_audio::setCardFrames(96);
	bool started = false;
	std::string const line = printed(stdout, [&] { started = host_audio::start("hw:TEST"); });
	host_audio::setCardFrames(host_audio::kCardFrames);
	CHECK(started);
	CHECK_EQUAL(96u, host_audio::cardFrames());
	untilLost();
	host_audio::stop();
	CHECK_EQUAL(0u, host_audio::cardFrames());
	STRCMP_CONTAINS("card buffer 96 frames", line.c_str());
	STRCMP_CONTAINS("period 32; buffer 96; ", joined(fake_alsa::calls()).c_str());
}

// What the pad latency measurement asks from the player's sink: the frames queued, as ALSA says, or -1.
TEST(AlsaCard, ItSaysHowManyFramesAreQueuedOnThePlayersThread) {
	struct Asks : master_record::PeriodSink {
		void period(int32_t const* /*frames*/, size_t /*count*/) noexcept override { said = host_audio::framesInCard(); }
		long said = 0;
	} asks;
	auto const said = [&asks](fake_alsa::Script const& script) {
		fake_alsa::start(script);
		host_audio::setSink(&asks);
		CHECK(host_audio::start("hw:TEST"));
		untilLost();
		host_audio::setSink(nullptr);
		host_audio::stop();
		return asks.said;
	};
	CHECK_EQUAL(128, said({.delay = 128, .writes = {32}}));
	CHECK_EQUAL(-1, said({.delayResult = -EPIPE, .delay = 128, .writes = {32}}));
	CHECK_EQUAL(-1, host_audio::framesInCard()); // no device open
}

// Each period: a wait for room, then the write. Dry, the card is prepared and written the same period with no wait. An
// error ALSA recovers from: the same, with no underrun counted.
TEST(AlsaCard, ItWaitsForRoomThenWritesAndRecoversWithoutWaitingAgain) {
	fake_alsa::start({.writes = {32, -EPIPE, 32, -ESTRPIPE, -EINTR, 32}});
	CHECK(host_audio::start("hw:TEST"));
	untilLost();
	CHECK_EQUAL(3u, host_audio::getStats().periods);
	CHECK_EQUAL(1u, host_audio::getStats().underruns);
	host_audio::stop();
	std::string const suspended = "recover " + std::to_string(-ESTRPIPE) + " 1; ";
	std::string const interrupted = "recover " + std::to_string(-EINTR) + " 1; ";
	std::string const gone = "recover " + std::to_string(-ENODEV) + " 1; ";
	std::string const expected = "wait 100; write 32; wait 100; write 32; prepare; write 32; wait 100; write 32; " + suspended
	                             + "write 32; " + interrupted + "write 32; wait 100; write 32; " + gone
	                             + "close; "; // gone: closed, not drained
	STRCMP_EQUAL(expected.c_str(), joined(playing()).c_str());
}

namespace {
/// Waits until the card is lost, this long at most.
bool lostWithin(double seconds) {
	for (int i = 0; i < seconds * 1000 && !host_audio::lost(); i++) {
		usleep(1000);
	}
	return host_audio::lost();
}
double secondsOf(std::function<void()> const& work) {
	auto const start = std::chrono::steady_clock::now();
	work();
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
} // namespace

// A card that is dry again each time it is started, though it isn't unplugged: given up after a few tries, not tried for ever
// by a real-time thread. The keeper then closes it and looks for a card again.
TEST(AlsaCard, ACardThatIsDryAgainAndAgainIsLost) {
	fake_alsa::start({.writes = {32, 32}, .then = -EPIPE});
	CHECK(host_audio::start("hw:TEST"));
	bool const lost = lostWithin(1);
	host_audio::stop();
	CHECK(lost);
	CHECK_EQUAL(2u, host_audio::getStats().periods);
	CHECK(host_audio::getStats().underruns <= 10);
	STRCMP_EQUAL("close", fake_alsa::calls().back().c_str());
	CHECK(joined(fake_alsa::calls()).find("drain") == std::string::npos);
}

// Dry now and then, with periods played between, it is as it always was: an underrun each time.
TEST(AlsaCard, ACardThatIsDryNowAndThenPlaysOn) {
	std::vector<long> writes;
	for (int i = 0; i < 40; i++) {
		writes.insert(writes.end(), {-EPIPE, -EPIPE, 32});
	}
	fake_alsa::start({.writes = writes});
	CHECK(host_audio::start("hw:TEST"));
	untilLost();
	CHECK_EQUAL(40u, host_audio::getStats().periods);
	CHECK_EQUAL(80u, host_audio::getStats().underruns);
}

// A card that can't be made ready again is gone, whatever its write said.
TEST(AlsaCard, ACardThatCantBePreparedIsLost) {
	fake_alsa::start({.writes = {32}, .then = -EPIPE, .prepareResult = -EIO});
	CHECK(host_audio::start("hw:TEST"));
	bool const lost = lostWithin(1);
	host_audio::stop();
	CHECK(lost);
	STRCMP_EQUAL("wait 100; write 32; wait 100; write 32; prepare; close; ", joined(playing()).c_str());
}

// A card that says nothing more, neither room nor an error: lost within a second. Asked to stop before that, the player and
// the close don't wait for it either.
TEST(AlsaCard, ACardThatFallsSilentIsLostAndHoldsNoStopUp) {
	fake_alsa::start({.writes = {32, 32}, .fallsSilent = true});
	CHECK(host_audio::start("hw:TEST"));
	CHECK(lostWithin(1));
	CHECK(secondsOf([] { host_audio::stop(); }) < 0.3);
	fake_alsa::start({.writes = {32, 32}, .fallsSilent = true});
	CHECK(host_audio::start("hw:TEST"));
	while (host_audio::getStats().periods < 2) {
		usleep(100);
	}
	CHECK(secondsOf([] { host_audio::stop(); }) < 0.3);
	STRCMP_EQUAL("close", fake_alsa::calls().back().c_str());
}

// A write the card takes only part of: the rest goes next, and the card gets each frame of the ring once, in order. The
// recorder gets whole periods.
TEST(AlsaCard, APeriodTakenInPartsIsSentWhole) {
	struct Counts : master_record::PeriodSink {
		void period(int32_t const* /*frames*/, size_t count) noexcept override { frames += count; }
		size_t frames = 0;
	} recorder;
	for (int32_t i = 0; i < 256; i++) {
		getTxBufferStart()[i] = (i + 1) << 8;
	}
	int32_t const* const from = (int32_t const*)getTxBufferCurrentPlace();
	fake_alsa::start({.writes = {32, 10, 22, 1, -EINTR, 31, 32}});
	host_audio::setSink(&recorder);
	CHECK(host_audio::start("hw:TEST"));
	untilLost();
	host_audio::setSink(nullptr);
	CHECK_EQUAL(4u, host_audio::getStats().periods);
	host_audio::stop();
	CHECK_EQUAL(128u, recorder.frames);
	auto const* const got = reinterpret_cast<int32_t const*>(fake_alsa::taken().data());
	CHECK_EQUAL(128 * 4 * sizeof(int32_t), fake_alsa::taken().size());
	size_t const first = size_t(from - getTxBufferStart());
	for (size_t i = 0; i < 128; i++) {
		CHECK_EQUAL(int32_t((first + 2 * i) % 256 + 1) << 8, got[i * 4]);
		CHECK_EQUAL(int32_t((first + 2 * i + 1) % 256 + 1) << 8, got[i * 4 + 1]);
	}
	std::fill(getTxBufferStart(), getTxBufferEnd(), 0);
}

// stop() while it plays: what the card holds is played out (drained), then the card closed.
TEST(AlsaCard, StoppedItIsDrainedThenClosed) {
	fake_alsa::start({.writes = std::vector<long>(1 << 22, 32)});
	CHECK(host_audio::start("hw:TEST"));
	while (host_audio::getStats().periods < 10) {
		usleep(100);
	}
	host_audio::stop();
	CHECK_FALSE(host_audio::lost());
	auto const& calls = fake_alsa::calls();
	STRCMP_EQUAL("write 32", calls[calls.size() - 3].c_str());
	STRCMP_EQUAL("drain", calls[calls.size() - 2].c_str());
	STRCMP_EQUAL("close", calls.back().c_str());
}

// A card that isn't there: the reason to the caller that asks for it, and ALSA's own line kept off stderr; else a line
// on stderr.
TEST(AlsaCard, ACardThatWontOpenSaysWhy) {
	fake_alsa::start({.openResult = -ENODEV});
	std::string why;
	std::string const quiet = printed(stderr, [&] { CHECK_FALSE(host_audio::start("hw:TEST", &why)); });
	STRCMP_EQUAL("", quiet.c_str());
	STRCMP_EQUAL("No such device", why.c_str());
	STRCMP_EQUAL("own error lines; open hw:TEST playback 0; ALSA's error lines; ", joined(fake_alsa::calls()).c_str());
	std::string const line = printed(stderr, [] { CHECK_FALSE(host_audio::start("hw:TEST")); });
	STRCMP_EQUAL("host_audio: open hw:TEST: No such device\n", line.c_str());
}

// A card that won't take the ring's rate or periods is closed again.
TEST(AlsaCard, ACardWithOtherPeriodsIsClosedAgain) {
	fake_alsa::start({.period = 64});
	std::string why;
	CHECK_FALSE(host_audio::start("hw:TEST", &why));
	STRCMP_EQUAL("won't take 44100 Hz in 32-frame periods: got other values", why.c_str());
	STRCMP_EQUAL("close; ", joined(playing()).c_str());
	fake_alsa::start({.paramsResult = -EINVAL});
	std::string const line = printed(stderr, [] { CHECK_FALSE(host_audio::start("hw:TEST")); });
	STRCMP_EQUAL("host_audio: hw:TEST won't take 44100 Hz in 32-frame periods (Invalid argument)\n", line.c_str());
}

// No card ("null"): played at a card's pace, and it says so. A start while it plays is refused, and the card in use
// stays as it is.
TEST(AlsaCard, TheNullCardPlaysAndAStartWhilePlayingIsRefused) {
	fake_alsa::start({});
	std::string const line = printed(stdout, [] { CHECK(host_audio::start("null")); });
	STRCMP_EQUAL("host_audio: no sound card (null), played at 44100 Hz in 32-frame periods\n", line.c_str());
	std::string why;
	CHECK_FALSE(host_audio::start("hw:TEST", &why));
	STRCMP_EQUAL("playing already", why.c_str());
	CHECK_EQUAL(0u, fake_alsa::calls().size());
	usleep(100000);
	host_audio::stop();
	CHECK(host_audio::getStats().periods >= 100); // 138 due
	CHECK(host_audio::getStats().periods <= 1000);
}

// Cards of other shapes, and which of several plays (host_audio::kAnyInterface).
namespace {
using fake_alsa::Shape;
fake_alsa::Card const kEvo4{};
fake_alsa::Card const kXr18{.id = "XR18", .name = "XR18", .shapes = {{SND_PCM_FORMAT_S32_LE, 18}}};
fake_alsa::Card const kXr18Packed{.id = "XR18", .name = "XR18", .shapes = {{SND_PCM_FORMAT_S24_3LE, 18}}};
fake_alsa::Card const kXr18At48{.id = "XR18", .name = "XR18", .shapes = {{SND_PCM_FORMAT_S32_LE, 18}}, .lowestRate = 48000, .highestRate = 48000};
fake_alsa::Card const kPush2{.id = "Push", .name = "Ableton Push 2", .playback = false};
fake_alsa::Card const kMidihub{.id = "MH24V00BD", .name = "Midihub MH-24V00BD", .playback = false};
// More outputs than any interface here, so that only what they are keeps them from being picked.
fake_alsa::Card const kHdmi{.id = "HDMI", .name = "HDMI", .driver = "HDA-Intel", .shapes = {{SND_PCM_FORMAT_S32_LE, 32}}};
fake_alsa::Card const kBoardCodec{.id = "Imola", .name = "Arduino-Imola", .driver = "qcm2290", .shapes = {{SND_PCM_FORMAT_S32_LE, 32}}};

constexpr int32_t kLeft = 0x12345678;
constexpr int32_t kRight = -0x12345678; // 0xEDCBA988
/// Every frame of the ring, so that whichever period is written last has them.
void fillRing() {
	int32_t* const ring = getTxBufferStart();
	for (int32_t* at = ring; at < getTxBufferEnd(); at += 2) {
		at[0] = kLeft;
		at[1] = kRight;
	}
}
/// The bytes of a period of 32 frames, each of these and then zeros up to frameBytes.
std::vector<unsigned char> periodOf(std::vector<unsigned char> const& leftAndRight, size_t frameBytes) {
	std::vector<unsigned char> bytes;
	for (int i = 0; i < 32; i++) {
		bytes.insert(bytes.end(), leftAndRight.begin(), leftAndRight.end());
		bytes.resize(bytes.size() + frameBytes - leftAndRight.size(), 0);
	}
	return bytes;
}
/// Plays two periods to whichever card is picked, and gives the calls. What the engine's log said goes to said.
std::string playedOn(std::vector<fake_alsa::Card> cards, std::string* said = nullptr) {
	fake_alsa::start({.cards = std::move(cards), .writes = {100, 100}});
	fillRing();
	bool started = false;
	std::string const lines = printed(stdout, [&] { started = host_audio::start("auto"); });
	CHECK(started);
	untilLost();
	host_audio::stop();
	if (said != nullptr) {
		*said = lines;
	}
	return joined(fake_alsa::calls());
}
/// Why no card of these plays.
std::string refusedOn(std::vector<fake_alsa::Card> cards) {
	fake_alsa::start({.cards = std::move(cards)});
	std::string why;
	CHECK_FALSE(host_audio::start("auto", &why));
	return why;
}
void check(std::vector<unsigned char> const& expected) {
	CHECK_EQUAL(expected.size(), fake_alsa::lastPeriod().size());
	MEMCMP_EQUAL(expected.data(), fake_alsa::lastPeriod().data(), expected.size());
}
std::string const kEvo4Calls = "own error lines; open hw:EVO4 playback 0; ALSA's error lines; interleaved; S32_LE; channels 4; "
                               "rate 44100; period 32; buffer 128; params; wait 100; write 32; wait 100; write 32; ";
} // namespace

// The EVO 4 alone among what is always plugged in: found, and opened and written to as when it is named, call for call,
// byte for byte, and with the line the log always had.
TEST(AlsaCard, TheEvo4FoundIsPlayedAsTheEvo4Named) {
	std::string said;
	std::string const calls = playedOn({kBoardCodec, kHdmi, kPush2, kEvo4, kMidihub}, &said);
	STRNCMP_EQUAL(kEvo4Calls.c_str(), calls.c_str(), kEvo4Calls.size());
	STRCMP_EQUAL("host_audio: hw:EVO4 at 44100 Hz, DMA period 32 frames, card buffer 128 frames, TX ring 128 frames\n",
	             said.c_str());
	check(periodOf({0x78, 0x56, 0x34, 0x12, 0x88, 0xA9, 0xCB, 0xED}, 16));
	std::string why;
	fake_alsa::start({.cards = {kEvo4}, .writes = {32, 32}});
	CHECK(host_audio::start("hw:EVO4", &why));
	untilLost();
	host_audio::stop();
	STRCMP_EQUAL(calls.c_str(), joined(fake_alsa::calls()).c_str());
}

// 18 outputs: the mix on the first two, silence on the other 16.
TEST(AlsaCard, AnInterfaceWith18OutputsPlaysTheMixOnTheFirstTwo) {
	std::string said;
	std::string const calls = playedOn({kXr18}, &said);
	STRCMP_CONTAINS("interleaved; S32_LE; channels 18; rate 44100; period 32; buffer 128; params; ", calls.c_str());
	STRCMP_CONTAINS("TX ring 128 frames, 18 channels of S32_LE\n", said.c_str());
	check(periodOf({0x78, 0x56, 0x34, 0x12, 0x88, 0xA9, 0xCB, 0xED}, 18 * 4));
}

namespace {
/// Plays to this card with the engine writing the same frame again and again to the first two track pairs, and gives
/// whether the last period the card got is these.
void playedWithTracks(fake_alsa::Card const& card, std::vector<unsigned char> const& frame) {
	fake_alsa::start({.cards = {card}, .writes = std::vector<long>(1 << 16, 32), .pace = 44100});
	fillRing();
	CHECK(host_audio::start("auto"));
	CHECK_EQUAL(8u, host_audio::trackPairs());
	std::vector<int32_t> first;
	std::vector<int32_t> second;
	for (int i = 0; i < 128; i++) {
		first.insert(first.end(), {0x01020304, 0x05060708});
		second.insert(second.end(), {-1, 0x7FFFFFFF});
	}
	while (host_audio::getStats().periods < 40) {
		host_audio::trackRing().write(0, 128, {first.data(), second.data()});
		usleep(200);
	}
	host_audio::stop();
	check(periodOf(frame, frame.size()));
}
} // namespace

// The tracks beside the mix in the same write (track_ring.h): the first on outputs 3 and 4, the next on 5 and 6; the
// pairs with no track silent.
TEST(AlsaCard, TheTracksPlayOnThePairsAfterTheMix) {
	std::vector<unsigned char> frame{0x78, 0x56, 0x34, 0x12, 0x88, 0xA9, 0xCB, 0xED, 0x04, 0x03, 0x02, 0x01,
	                                 0x08, 0x07, 0x06, 0x05, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F};
	frame.resize(18 * 4, 0);
	playedWithTracks(kXr18, frame);
	frame = {0x56, 0x34, 0x12, 0xA9, 0xCB, 0xED, 0x03, 0x02, 0x01, 0x07, 0x06, 0x05, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F};
	frame.resize(18 * 3, 0);
	playedWithTracks(kXr18Packed, frame);
}

// Two outputs, or four, as the EVO 4 has (its loopback is the second two): none for tracks. Nor with no sound card.
TEST(AlsaCard, ACardWithTwoOrFourOutputsHasNoneForTracks) {
	auto const pairsOf = [](char const* device, unsigned channels) {
		fake_alsa::start({.cards = {{.shapes = {{SND_PCM_FORMAT_S32_LE, channels}}}}, .writes = {32}});
		CHECK(host_audio::start(device));
		unsigned const pairs = host_audio::trackPairs();
		host_audio::stop();
		return pairs;
	};
	CHECK_EQUAL(0u, pairsOf("auto", 2));
	CHECK_EQUAL(0u, pairsOf("auto", 4));
	CHECK_EQUAL(1u, pairsOf("auto", 5));
	CHECK_EQUAL(2u, pairsOf("auto", 6));
	CHECK_EQUAL(8u, pairsOf("auto", 32));
	CHECK_EQUAL(0u, pairsOf("null", 18));
	CHECK_EQUAL(0u, host_audio::trackPairs());
}

// Packed 24-bit: the top three bytes of each sample.
TEST(AlsaCard, AnInterfaceWithPacked24BitSamplesGetsTheTop24Bits) {
	STRCMP_CONTAINS("interleaved; S24_3LE; channels 18; ", playedOn({kXr18Packed}).c_str());
	check(periodOf({0x56, 0x34, 0x12, 0xA9, 0xCB, 0xED}, 18 * 3));
}

TEST(AlsaCard, A16BitInterfaceGetsTheTop16Bits) {
	STRCMP_CONTAINS("interleaved; S16_LE; channels 2; ",
	                playedOn({{.id = "USB", .name = "USB", .shapes = {{SND_PCM_FORMAT_S16_LE, 2}}}}).c_str());
	check(periodOf({0x34, 0x12, 0xCB, 0xED}, 4));
}

// The most bits first: an interface that has both plays 24.
TEST(AlsaCard, TheBestSampleFormatIsUsed) {
	STRCMP_CONTAINS("interleaved; S24_3LE; channels 2; ",
	                playedOn({{.id = "USB", .name = "USB", .shapes = {{SND_PCM_FORMAT_S16_LE, 2}, {SND_PCM_FORMAT_S24_3LE, 2}}}})
	                    .c_str());
}

// The recorder's frames are the ring's, whatever the card's shape: 4 channels of 32 bits, the mix whole.
TEST(AlsaCard, TheRecorderGetsItsOwnShape) {
	struct Keeps : master_record::PeriodSink {
		void period(int32_t const* frames, size_t count) noexcept override {
			got.assign(frames, frames + count * master_record::kCardChannels);
		}
		std::vector<int32_t> got;
	} keeps;
	host_audio::setSink(&keeps);
	playedOn({kXr18Packed});
	host_audio::setSink(nullptr);
	CHECK_EQUAL(size_t(32 * 4), keeps.got.size());
	for (size_t i = 0; i < keeps.got.size(); i += 4) {
		CHECK_EQUAL(kLeft, keeps.got[i]);
		CHECK_EQUAL(kRight, keeps.got[i + 1]);
		CHECK_EQUAL(0, keeps.got[i + 2]);
		CHECK_EQUAL(0, keeps.got[i + 3]);
	}
}

// Two that can play: the one with more outputs, in whichever order they are plugged in. A named one is played all the same.
TEST(AlsaCard, OfTwoInterfacesTheOneWithMostOutputsPlays) {
	STRCMP_CONTAINS("open hw:XR18 playback 0; ", playedOn({kEvo4, kXr18}).c_str());
	STRCMP_CONTAINS("open hw:XR18 playback 0; ", playedOn({kXr18, kEvo4}).c_str());
	fake_alsa::start({.cards = {kEvo4, kXr18}, .writes = {32}});
	CHECK(host_audio::start("hw:EVO4"));
	untilLost();
	host_audio::stop();
	STRCMP_CONTAINS("open hw:EVO4 playback 0; ", joined(fake_alsa::calls()).c_str());
	CHECK(joined(fake_alsa::calls()).find("XR18") == std::string::npos);
}

// The better one takes its shape but won't start: the other plays, and the log says why.
TEST(AlsaCard, IfTheBestInterfaceWontOpenTheNextPlays) {
	auto broken = kXr18;
	broken.paramsResult = -EINVAL;
	std::string said;
	STRCMP_CONTAINS("params; close; own error lines; open hw:EVO4 playback 0; ", playedOn({kEvo4, broken}, &said).c_str());
	STRCMP_CONTAINS("passed over: XR18: won't take 44100 Hz in 32-frame periods: Invalid argument\n", said.c_str());
}

// What is always plugged in is never opened, even with nothing else there.
TEST(AlsaCard, OnlyUsbSoundCardsAreEverOpened) {
	STRCMP_EQUAL("no USB sound card is plugged in", refusedOn({kBoardCodec, kHdmi, kPush2, kMidihub}).c_str());
	STRCMP_EQUAL("", joined(fake_alsa::calls()).c_str());
	STRCMP_EQUAL("no USB sound card is plugged in", refusedOn({}).c_str());
}

// At a rate DeluQ has nothing for: words the player can act on, found and named alike, gone once a card plays.
TEST(AlsaCard, AnInterfaceAt96KiloHertzIsRefusedInWordsToActOn) {
	auto at96 = kXr18;
	at96.lowestRate = at96.highestRate = 96000;
	STRCMP_EQUAL("XR18 at 96 kHz: set 44.1 or 48", refusedOn({at96}).c_str());
	STRCMP_EQUAL("XR18 at 96 kHz: set 44.1 or 48", host_audio::wrongRate().c_str());
	std::string why;
	CHECK_FALSE(host_audio::start("hw:XR18", &why));
	STRCMP_EQUAL("XR18 at 96 kHz: set 44.1 or 48", why.c_str());
	std::string said;
	STRCMP_CONTAINS("open hw:EVO4 playback 0; ", playedOn({at96, kEvo4}, &said).c_str());
	STRCMP_CONTAINS("passed over: XR18 at 96 kHz: set 44.1 or 48\n", said.c_str());
	STRCMP_EQUAL("", host_audio::wrongRate().c_str());
	// Never cut on the HDMI screen (38 characters), however long the card's name.
	refusedOn({{.id = "USB", .name = "Scarlett 18i20 USB", .lowestRate = 88200, .highestRate = 88200}});
	STRCMP_EQUAL("Scarlett at 88.2 kHz: set 44.1 or 48", host_audio::wrongRate().c_str());
}

// At 48 kHz and nothing else, as an XR18 comes: played there, converted, and nobody has to do a thing.
TEST(AlsaCard, AnInterfaceAt48KiloHertzPlaysConverted) {
	std::string said;
	std::string const calls = playedOn({kXr18At48}, &said);
	STRCMP_CONTAINS("interleaved; S32_LE; channels 18; rate 48000; period 32; buffer 160; params; woken for 35; software params; "
	                "wait 100; write 35; wait 100; write 35; ",
	                calls.c_str());
	STRCMP_CONTAINS("hw:XR18 at 48000 Hz, DMA period 32 frames, card buffer 160 frames, TX ring 128 frames, 18 channels of S32_LE, "
	                "converted from 44100 Hz\n",
	                said.c_str());
	STRCMP_EQUAL("", host_audio::wrongRate().c_str());
	CHECK_EQUAL(size_t(35 * 18 * 4), fake_alsa::lastPeriod().size());
}

namespace {
struct Records : master_record::PeriodSink {
	void period(int32_t const* frames, size_t count) noexcept override {
		if (got.size() < got.capacity()) {
			got.insert(got.end(), frames, frames + count * master_record::kCardChannels);
		}
		inCard = host_audio::framesInCard();
	}
	std::vector<int32_t> got;
	long inCard = 0;
};
/// The 32-bit samples of a channel, of all the card took.
std::vector<int32_t> channelOf(unsigned channel, unsigned channels) {
	std::vector<int32_t> samples;
	auto const& bytes = fake_alsa::taken();
	for (size_t at = channel * 4; at + 4 <= bytes.size(); at += channels * 4) {
		int32_t sample;
		std::memcpy(&sample, &bytes[at], 4);
		samples.push_back(sample);
	}
	return samples;
}
} // namespace

// 160 frames for 147 periods' worth, each sent whole though the card takes some in parts; at the level they went in, on the
// mix's two and on nothing else. What is recorded is the ring's own.
TEST(AlsaCard, TheConvertedMixIsWholeAndTheRecordingIsNotConverted) {
	std::vector<long> writes{20, 100, 1, -EINTR, 100, -EPIPE};
	writes.resize(150, 100);
	fake_alsa::start({.cards = {kXr18At48}, .writes = writes});
	fillRing();
	Records recorder;
	recorder.got.reserve(size_t(147) * 32 * 4);
	host_audio::setSink(&recorder);
	CHECK(host_audio::start("auto"));
	CHECK_EQUAL(8u, host_audio::trackPairs());
	untilLost();
	host_audio::setSink(nullptr);
	host_audio::stop();
	CHECK_EQUAL(146u, host_audio::getStats().periods); // 150 answers, of which two errors and two parts
	auto const left = channelOf(0, 18);
	auto const right = channelOf(1, 18);
	CHECK_EQUAL(size_t((146 * 32 * 160 + 146) / 147), left.size());
	for (size_t i = 100; i < left.size(); i++) { // past the converter's first 64
		DOUBLES_EQUAL(kLeft, left[i], 400); // of 2^31: -134 dB
		DOUBLES_EQUAL(kRight, right[i], 400);
	}
	for (unsigned channel = 2; channel < 18; channel++) {
		for (int32_t const sample : channelOf(channel, 18)) {
			CHECK_EQUAL(0, sample);
		}
	}
	CHECK_EQUAL(size_t(146 * 32 * 4), recorder.got.size());
	for (size_t i = 0; i < recorder.got.size(); i += 4) {
		CHECK_EQUAL(kLeft, recorder.got[i]);
		CHECK_EQUAL(kRight, recorder.got[i + 1]);
	}
}

// The tracks are converted beside the mix, each on its own pair.
TEST(AlsaCard, TheTracksAreConvertedToo) {
	fake_alsa::start({.cards = {kXr18At48}, .writes = std::vector<long>(1 << 16, 35), .pace = 48000});
	fillRing();
	CHECK(host_audio::start("auto"));
	std::vector<int32_t> first;
	std::vector<int32_t> second;
	for (int i = 0; i < 128; i++) {
		first.insert(first.end(), {0x11020304, 0x15060708});
		second.insert(second.end(), {-0x11111111, 0x7FFFFFFF});
	}
	while (host_audio::getStats().periods < 40) {
		host_audio::trackRing().write(0, 128, {first.data(), second.data()});
		usleep(200);
	}
	host_audio::stop();
	int32_t frame[18];
	std::memcpy(frame, fake_alsa::lastPeriod().data(), sizeof(frame));
	int32_t const expected[18] = {kLeft, kRight, 0x11020304, 0x15060708, -0x11111111, 0x7FFFFFFF};
	for (int i = 0; i < 18; i++) {
		DOUBLES_EQUAL(expected[i], frame[i], 400);
	}
}

// What the card has is counted in the ring's frames, as the clock Link will use counts them: 160 of its own are 147, and the
// converter holds 32 more (less the part of one that the first period runs ahead).
TEST(AlsaCard, WhatAConvertedCardHoldsIsCountedInTheRingsFrames) {
	fake_alsa::start({.cards = {kXr18At48}, .delay = 160, .writes = {35}});
	Records recorder;
	host_audio::setSink(&recorder);
	CHECK(host_audio::start("auto"));
	untilLost();
	host_audio::setSink(nullptr);
	host_audio::stop();
	CHECK_EQUAL(147 + 32, recorder.inCard);
}

// No 32-frame periods: played in the shortest it has, with three of them for a buffer, the ring's periods one by one.
TEST(AlsaCard, AnInterfaceWithNo32FramePeriodsPlaysInLongerOnes) {
	fake_alsa::Card const dongle{.id = "Dongle", .name = "Dongle", .shapes = {{SND_PCM_FORMAT_S16_LE, 2}}, .shortestPeriod = 45};
	std::string said;
	std::string const calls = playedOn({dongle}, &said);
	STRCMP_CONTAINS("S16_LE; channels 2; rate 44100; period 64; buffer 192; params; woken for 32; starts at 160; software params; "
	                "wait 100; write 32; wait 100; write 32; ",
	                calls.c_str());
	STRCMP_CONTAINS("DMA period 64 frames, card buffer 192 frames, TX ring 128 frames, 2 channels of S16_LE, the shortest period it "
	                "has: heard later than with 32\n",
	                said.c_str());
	check(periodOf({0x34, 0x12, 0xCB, 0xED}, 4));
	// Room for all at once, and still a period at a time: 15/16 of its time apart, but for the quarter one may catch up.
	fake_alsa::start({.cards = {dongle}, .writes = std::vector<long>(100, 32)});
	CHECK(host_audio::start("auto"));
	double const took = secondsOf(&untilLost);
	host_audio::stop();
	CHECK(took > 98 * 0.00068);
}

// The two together, as a full-speed interface at 48 kHz has them. And one with nothing up to 1024 frames is refused.
TEST(AlsaCard, LongPeriodsAndConversionGoTogetherAndTheLongestIs1024) {
	auto both = kXr18At48;
	both.shortestPeriod = 48;
	STRCMP_CONTAINS("rate 48000; period 64; buffer 192; params; woken for 35; starts at 157; ", playedOn({both}).c_str());
	auto slow = kEvo4;
	slow.shortestPeriod = 1025;
	STRCMP_EQUAL("EVO4: won't play in periods of 32 to 1024 frames (its shortest is 1025)", refusedOn({slow}).c_str());
	STRCMP_EQUAL("", host_audio::wrongRate().c_str());
}

// An interface that says 44.1 and goes on at 48 (Linux plays on): told by its pace. One at its rate is left alone.
TEST(AlsaCard, AnInterfaceThatRunsFasterThanAskedIsTold) {
	auto const saidAt = [](double pace) {
		fake_alsa::start({.cards = {kXr18}, .writes = std::vector<long>(1 << 16, 32), .pace = pace});
		CHECK(host_audio::start("auto"));
		std::string said;
		for (int i = 0; i < 250 && said.empty(); i++) { // 2.5 s: two readings
			usleep(10000);
			said = host_audio::wrongRate();
		}
		host_audio::stop();
		return said;
	};
	STRCMP_EQUAL("XR18 is at 48 kHz: set it to 44.1", saidAt(48000).c_str());
	STRCMP_EQUAL("", saidAt(44100).c_str());
}

namespace {
/// While one lives, time is the stand-in card's own (fake_alsa::ticks()). No player runs as it comes or goes.
struct CardsTime {
	CardsTime() { host_audio::setClock(&fake_alsa::ticks); }
	~CardsTime() { host_audio::setClock(nullptr); }
	static double now() { return double(fake_alsa::ticks()) / DELUGE_CLOCKS_PER; }
};
fake_alsa::Script playingAt(fake_alsa::Card const& card, double rate) {
	return {.cards = {card}, .writes = std::vector<long>(1 << 18, 32), .byItself = rate}; // three minutes
}
/// What is said of the card that plays, once anything is, or in this many seconds.
std::string saidWithin(double seconds) {
	std::string said;
	for (double const until = CardsTime::now() + seconds; CardsTime::now() < until && !host_audio::lost() && said.empty();) {
		usleep(100);
		said = host_audio::wrongRate();
	}
	return said;
}
} // namespace

// What the EVO 4 did for a day with nothing to show it: the card is at its rate, but a tenth of its time takes nothing.
TEST(AlsaCard, ACardThatPlaysSlowIsTold) {
	auto const saidAt = [](double rate) {
		CardsTime cards;
		fake_alsa::start(playingAt(kEvo4, rate));
		CHECK(host_audio::start("auto"));
		std::string const said = saidWithin(45);
		CHECK_EQUAL(0u, host_audio::getStats().underruns);
		std::string why;
		CHECK_FALSE(host_audio::openAgain(why)); // it has the default's
		host_audio::stop();
		return said;
	};
	STRCMP_EQUAL("EVO4 plays 9.8 % slow: replug it", saidAt(39780).c_str());
	STRCMP_EQUAL("", saidAt(44100).c_str());
}

// With a shorter buffer than the default asked for, the default comes back by itself, and nobody is told to do anything.
TEST(AlsaCard, ACardThatPlaysSlowWithAShorterBufferIsOpenedAgainWithTheDefault) {
	CardsTime cards;
	std::vector<std::string> log;
	SoundCardKeeper keeper("(any USB interface)",
	                       {.open = [](std::string& whyNot) { return host_audio::start("auto", &whyNot); },
	                        .lost = [] { return host_audio::lost(); },
	                        .close =
	                            [] {
		                            host_audio::stop();
		                            STRCMP_CONTAINS("buffer 96; ", joined(fake_alsa::calls()).c_str());
		                            fake_alsa::start(playingAt(kEvo4, 44100)); // the board's, with 128
	                            },
	                        .again = &host_audio::openAgain},
	                       5, [&log](std::string const& line) { log.push_back(line); });
	fake_alsa::start(playingAt(kEvo4, 39780));
	host_audio::setCardFrames(96);
	CHECK(keeper.tick(0));
	for (double const until = CardsTime::now() + 60; CardsTime::now() < until && keeper.opens() < 2;) {
		usleep(100);
		STRCMP_EQUAL("", host_audio::wrongRate().c_str());
		CHECK(keeper.tick(CardsTime::now()));
	}
	CHECK_EQUAL(2u, keeper.opens());
	CHECK_EQUAL(size_t(1), log.size());
	STRCMP_EQUAL("sound card: EVO4 plays 9.8 % slow with a buffer of 96 frames: 128 from now on; opened again", log[0].c_str());
	STRCMP_EQUAL("", saidWithin(30).c_str());
	host_audio::stop();
	STRCMP_CONTAINS("period 32; buffer 128; ", joined(fake_alsa::calls()).c_str());
	host_audio::setCardFrames(host_audio::kCardFrames);
}

// An interface that takes 44.1 kHz and 48, and runs at its own whatever it is told: opened at that, and back once it is changed
// on the interface. Nobody is told to do anything.
TEST(AlsaCard, AnInterfaceIsOpenedAgainAtTheRateItRunsAt) {
	auto both = kXr18;
	both.highestRate = 48000;
	CardsTime cards;
	std::vector<std::string> log;
	double runsAt = 48000;
	SoundCardKeeper keeper("(any USB interface)",
	                       {.open = [](std::string& whyNot) { return host_audio::start("auto", &whyNot); },
	                        .lost = [] { return host_audio::lost(); },
	                        .close =
	                            [&] {
		                            host_audio::stop();
		                            fake_alsa::start(playingAt(both, runsAt));
	                            },
	                        .again = &host_audio::openAgain},
	                       5, [&log](std::string const& line) { log.push_back(line); });
	auto const playFor = [&](double seconds) {
		for (double const until = CardsTime::now() + seconds; CardsTime::now() < until && !host_audio::lost();) {
			usleep(100);
			STRCMP_EQUAL("", host_audio::wrongRate().c_str());
			CHECK(keeper.tick(CardsTime::now()));
		}
	};
	fake_alsa::start(playingAt(both, runsAt));
	CHECK(keeper.tick(0));
	playFor(12);
	CHECK_EQUAL(2u, keeper.opens());
	STRCMP_EQUAL("sound card: XR18 is at 48 kHz, not the 44.1 it was opened at: DeluQ converts to that; opened again", log[0].c_str());
	runsAt = 44100;
	keeper.stop(); // plugged in again, with its rate changed meanwhile
	CHECK(keeper.tick(CardsTime::now() + 10));
	playFor(12);
	CHECK_EQUAL(4u, keeper.opens());
	CHECK_EQUAL(size_t(2), log.size());
	STRCMP_EQUAL("sound card: XR18 is at 44.1 kHz, not the 48 it was opened at; opened again", log[1].c_str());
	host_audio::stop();
	STRCMP_CONTAINS("rate 44100; period 32; buffer 128; params; wait 100; ", joined(fake_alsa::calls()).c_str());
}

// Unplugged while it plays, another plugged in, then the first again: the keeper plays whichever is there.
TEST(AlsaCard, UnpluggedAndPluggedBackTheKeeperFindsWhatIsThere) {
	std::vector<std::string> log;
	SoundCardKeeper keeper("(any USB interface)",
	                       {.open = [](std::string& whyNot) { return host_audio::start("auto", &whyNot); },
	                        .lost = [] { return host_audio::lost(); },
	                        .close = [] { host_audio::stop(); }},
	                       5, [&log](std::string const& line) { log.push_back(line); });
	auto const opened = [](char const* device) {
		return joined(fake_alsa::calls()).find(std::string("open ") + device + " playback 0; ") != std::string::npos;
	};
	// The stand-in is asked and changed only while no player runs: from the tick that closes a lost card on.
	fake_alsa::start({.cards = {kXr18}, .writes = {32}});
	CHECK(keeper.tick(0));
	untilLost(); // unplugged
	CHECK_FALSE(keeper.tick(1));
	CHECK(opened("hw:XR18"));
	fake_alsa::start({});
	CHECK_FALSE(keeper.tick(6));
	fake_alsa::start({.cards = {kEvo4}, .writes = {32}});
	CHECK(keeper.tick(11));
	untilLost();
	CHECK_FALSE(keeper.tick(12));
	CHECK(opened("hw:EVO4"));
	fake_alsa::start({.cards = {kEvo4, kXr18}, .writes = {32}});
	CHECK(keeper.tick(17));
	untilLost();
	keeper.stop();
	CHECK(opened("hw:XR18"));
	STRCMP_EQUAL("sound card (any USB interface) found after 10 s", log[2].c_str());
}
