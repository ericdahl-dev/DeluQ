// The EVO 4's card (../unit/firmware/host_audio_alsa.cpp) against a stand-in for ALSA (fake_alsa.h): the calls it makes,
// in order, from start() to stop(), and what it says when a card won't open. Under ThreadSanitizer, like every test here.
#include "CppUTest/TestHarness.h"
#include "fake_alsa.h"
#include "host_audio.h"
#include "master_record.h"
#include <cerrno>
#include <cstdio>
#include <string>
#include <unistd.h>
#include <vector>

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
