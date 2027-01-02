// A DeluQ instance (deluq_instance.h, Dex drxaap06): what deluq, the engine service's program, does from the song's
// load to the clean stop, and its two parts that need no firmware: the sound card keeper (sound_card_keeper.h), which
// waits for a card that isn't there, and the status line the instance logs every period.
// The sound card here is a fake (ALSA's is host_audio's, checked on the board): it opens or it doesn't, as the test
// says, and plays nothing, so the engine renders nothing (as on a PC with no card).
#include "CppUTest/TestHarness.h"
#include "deluq_instance.h"
#include "host_stop.h"
#include "playback/playback_handler.h"
#include "popup_text.h"
#include "processing/engines/audio_engine.h"
#include "scheduler_api.h"
#include "sound_card_keeper.h"
#include "storage/flash_storage.h"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <string>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
/// A sound card that is plugged in or not, as the test says, and what the keeper did with it.
struct FakeCard {
	std::atomic<bool> there = true; ///< The test's thread plugs it in while the firmware's thread looks for it
	bool lost = false;
	int opens = 0;  ///< Tries to open it
	int closes = 0;
	SoundCardKeeper::Card card() {
		return {.open =
		            [this](std::string& whyNot) {
			            opens++;
			            if (!there) {
				            whyNot = "No such device"; // ALSA's words for ENODEV, as snd_strerror() gives them
			            }
			            return there.load();
		            },
		        .lost = [this] { return lost; },
		        .close = [this] { closes++; }};
	}
};

struct Lines {
	std::vector<std::string> lines;
	std::function<void(std::string const&)> log() {
		return [this](std::string const& line) { lines.push_back(line); };
	}
	int with(char const* part) const {
		int n = 0;
		for (auto const& line : lines) {
			n += line.find(part) != std::string::npos ? 1 : 0;
		}
		return n;
	}
};
} // namespace

TEST_GROUP(SoundCardKeeper){};

// A card that is there is opened at the first tick, and nothing is said: the card's own line (host_audio's) says it.
TEST(SoundCardKeeper, ACardThatIsThereIsOpenedAtOnce) {
	FakeCard card;
	Lines said;
	SoundCardKeeper keeper("hw:EVO4", card.card(), 5, said.log());
	CHECK_FALSE(keeper.playing());
	CHECK(keeper.tick(100.0));
	CHECK(keeper.playing());
	CHECK_EQUAL(1, card.opens);
	CHECK(keeper.tick(100.1)); // and left alone from then on
	CHECK_EQUAL(1, card.opens);
	CHECK_EQUAL(0, (int)said.lines.size());
}

// No EVO 4: the keeper tries again every 5 s, no sooner, and says so once, with ALSA's reason, not at every try.
TEST(SoundCardKeeper, AMissingCardIsTriedAgainEveryPeriodAndSaidOnce) {
	FakeCard card;
	card.there = false;
	Lines said;
	SoundCardKeeper keeper("hw:EVO4", card.card(), 5, said.log());
	CHECK_FALSE(keeper.tick(0.0));
	CHECK_EQUAL(1, card.opens);
	CHECK_FALSE(keeper.tick(0.1));
	CHECK_FALSE(keeper.tick(4.9));
	CHECK_EQUAL(1, card.opens);
	CHECK_FALSE(keeper.tick(5.0));
	CHECK_EQUAL(2, card.opens);
	CHECK_FALSE(keeper.tick(10.0));
	CHECK_EQUAL(3, card.opens);
	CHECK_EQUAL(1, (int)said.lines.size());
	STRCMP_EQUAL("sound card hw:EVO4 not there (No such device): trying again every 5 s; the engine runs on without "
	             "sound",
	             said.lines[0].c_str());
}

// Still no card a long time later: one more line every 60 tries (5 minutes at 5 s), so the log shows it is still
// waiting without filling up.
TEST(SoundCardKeeper, AStillMissingCardIsSaidAgainEverySixtyTries) {
	FakeCard card;
	card.there = false;
	Lines said;
	SoundCardKeeper keeper("hw:EVO4", card.card(), 5, said.log());
	for (int i = 0; i <= 60; i++) {
		keeper.tick(i * 5.0);
	}
	CHECK_EQUAL(61, card.opens);
	CHECK_EQUAL(2, (int)said.lines.size());
	STRCMP_EQUAL("sound card hw:EVO4 still not there after 300 s (No such device)", said.lines[1].c_str());
}

// The card plugged in while the keeper waits: found at the next try, and said.
TEST(SoundCardKeeper, ACardPluggedInLaterIsFoundAtTheNextTry) {
	FakeCard card;
	card.there = false;
	Lines said;
	SoundCardKeeper keeper("hw:EVO4", card.card(), 5, said.log());
	keeper.tick(0.0);
	keeper.tick(5.0);
	card.there = true;
	CHECK_FALSE(keeper.tick(7.0)); // not before the next try is due
	CHECK(keeper.tick(10.0));
	CHECK(keeper.playing());
	CHECK_EQUAL(2, (int)said.lines.size());
	STRCMP_EQUAL("sound card hw:EVO4 found after 10 s", said.lines[1].c_str());
}

// The card unplugged while it plays: closed, said, and waited for like one that was never there.
TEST(SoundCardKeeper, ACardThatGoesAwayIsClosedAndWaitedFor) {
	FakeCard card;
	Lines said;
	SoundCardKeeper keeper("hw:EVO4", card.card(), 5, said.log());
	CHECK(keeper.tick(0.0));
	card.lost = true;
	card.there = false;
	CHECK_FALSE(keeper.tick(20.0));
	CHECK_EQUAL(1, card.closes);
	CHECK_FALSE(keeper.playing());
	CHECK_EQUAL(1, (int)said.lines.size());
	STRCMP_EQUAL("sound card hw:EVO4 gone: trying again every 5 s; the engine runs on without sound",
	             said.lines[0].c_str());
	CHECK_FALSE(keeper.tick(21.0)); // not tried at once
	CHECK_EQUAL(1, card.opens);
	CHECK_FALSE(keeper.tick(25.0));
	CHECK_EQUAL(2, card.opens);
	card.there = true;
	card.lost = false;
	CHECK(keeper.tick(30.0));
	STRCMP_EQUAL("sound card hw:EVO4 found after 10 s", said.lines.back().c_str());
	CHECK_EQUAL(2, (int)keeper.opens());
}

// The reason changes while it waits, such as an interface plugged in that can't play: said at the next try, once.
TEST(SoundCardKeeper, AnotherReasonIsSaidAtOnce) {
	Lines said;
	std::string reason = "no USB sound card is plugged in";
	SoundCardKeeper keeper("(any USB interface)",
	                       {.open =
	                            [&](std::string& whyNot) {
		                            whyNot = reason;
		                            return false;
	                            },
	                        .lost = [] { return false; },
	                        .close = [] {}},
	                       5, said.log());
	keeper.tick(0);
	keeper.tick(5);
	CHECK_EQUAL(1, (int)said.lines.size());
	reason = "XR18 at 96 kHz: set 44.1 or 48";
	keeper.tick(10);
	keeper.tick(15);
	CHECK_EQUAL(2, (int)said.lines.size());
	STRCMP_EQUAL("sound card (any USB interface) still not there after 10 s (XR18 at 96 kHz: set 44.1 or 48)",
	             said.lines[1].c_str());
}

// A card that plays, but not as it should with what was asked of it: closed and opened again in the same tick, which is said.
TEST(SoundCardKeeper, ACardToBeOpenedAgainIsAtOnce) {
	FakeCard card;
	Lines said;
	bool again = false;
	auto functions = card.card();
	functions.again = [&again](std::string& why) {
		why = "EVO4 plays 9.8 % slow";
		return std::exchange(again, false);
	};
	SoundCardKeeper keeper("hw:EVO4", functions, 5, said.log());
	keeper.tick(0);
	keeper.tick(1);
	CHECK_EQUAL(1, card.opens);
	again = true;
	CHECK(keeper.tick(2));
	CHECK_EQUAL(1, card.closes);
	CHECK_EQUAL(2, card.opens);
	CHECK_EQUAL(2u, keeper.opens());
	CHECK_EQUAL(1, (int)said.lines.size());
	STRCMP_EQUAL("sound card: EVO4 plays 9.8 % slow; opened again", said.lines[0].c_str());
	CHECK(keeper.tick(2.1));
	CHECK_EQUAL(2, card.opens);
	// It won't open again: looked for as any other that isn't there.
	again = true;
	card.there = false;
	CHECK_FALSE(keeper.tick(3));
	CHECK_FALSE(keeper.tick(7.9));
	CHECK_EQUAL(3, card.opens);
	STRCMP_CONTAINS("not there (No such device): trying again every 5 s", said.lines[2].c_str());
}

// The stop closes a card that is open, once, and none that isn't.
TEST(SoundCardKeeper, TheStopClosesAnOpenCardOnly) {
	FakeCard there;
	SoundCardKeeper open("hw:EVO4", there.card(), 5, [](std::string const&) {});
	open.tick(0.0);
	open.stop();
	open.stop();
	CHECK_EQUAL(1, there.closes);
	CHECK_FALSE(open.playing());

	FakeCard missing;
	missing.there = false;
	SoundCardKeeper waiting("hw:EVO4", missing.card(), 5, [](std::string const&) {});
	waiting.tick(0.0);
	waiting.stop();
	CHECK_EQUAL(0, missing.closes);
}

TEST_GROUP(EngineStatusLine){};

// The figures HeadlessPlayback printed at the end of a run, as one line: the worst audio routine call and the
// routine's share of real time are the period's (300 s on the board), the underruns the run's, with the period's new
// ones beside them. Worked by hand: 15 s of audio routine in 300 s is 5.0 %; 0.000312 s is 312 us. A quiet engine:
// nothing late, the ring never below 96 queued, no direness, no culls. Last, the period's longest gap between the end
// of one audio routine call and the start of the next (1bh1qsw7), and how much of it the firmware's thread spent on a
// CPU: a gap near the ring's 2.9 ms is a late render whatever the calls took; on CPU near the gap, other work on the
// thread (a task, the host's work between slices), well under it, the thread held off or asleep.
TEST(EngineStatusLine, SaysTheUnderrunsTheWorstAudioCallAndTheAudioLoad) {
	STRCMP_EQUAL("engine up 300 s: song playing, 0 underruns (0 new), worst audio call 312 us, audio load 5.0 %; engine "
	             "late 0 (0 new), late periods 0 (0 new), fewest queued 96, near misses 0, direness max 0, culls 0 (0 "
	             "new: 0 hard, 0 soft, 0 under min), voices culled 0; longest gap between audio calls 230 us (12 us on "
	             "CPU)",
	             deluq::statusLine({.upSeconds = 300.2,
	                                .periodSeconds = 300,
	                                .songPlaying = true,
	                                .soundCardPlaying = true,
	                                .underruns = 0,
	                                .newUnderruns = 0,
	                                .worstCallSeconds = 0.000312,
	                                .audioSeconds = 15,
	                                .longestGapSeconds = 0.00023,
	                                .longestGapCpuSeconds = 0.000012,
	                                .late = {.fewestQueued = 96}})
	                 .c_str());
	STRCMP_EQUAL("engine up 86400 s: song stopped, 7 underruns (2 new), worst audio call 4361 us, audio load 12.5 %; "
	             "engine late 0 (0 new), late periods 0 (0 new), fewest queued 128, near misses 0, direness max 0, culls "
	             "0 (0 new: 0 hard, 0 soft, 0 under min), voices culled 0; longest gap between audio calls 3100 us (2900 "
	             "us on CPU)",
	             deluq::statusLine({.upSeconds = 86400,
	                                .periodSeconds = 300,
	                                .songPlaying = false,
	                                .soundCardPlaying = true,
	                                .underruns = 7,
	                                .newUnderruns = 2,
	                                .worstCallSeconds = 0.004361,
	                                .audioSeconds = 37.5,
	                                .longestGapSeconds = 0.0031,
	                                .longestGapCpuSeconds = 0.0029})
	                 .c_str());
}

// The period's renders by length, those there were: upstream's two in turns, then with whole periods (engine patch 0025).
TEST(EngineStatusLine, SaysHowLongTheRendersWere) {
	auto const endOf = [](std::array<uint32_t, 9> const& renders) {
		std::string const line = deluq::statusLine({.longestGapCpuSeconds = 0.000012, .renders = renders});
		return line.substr(line.find(" on CPU)"));
	};
	STRCMP_EQUAL(" on CPU); renders of 0-15 frames 20655, 48-63 20654", endOf({20655, 0, 0, 20654}).c_str());
	STRCMP_EQUAL(" on CPU); renders of 64-79 frames 20655, 128-128 2", endOf({0, 0, 0, 0, 20655, 0, 0, 0, 2}).c_str());
	STRCMP_EQUAL(" on CPU)", endOf({}).c_str());
}

// The way from a render to the sound card's output and the card's clock against the host's (song_clock.h, card_clock.h), as
// far as they are known: neither with no card, and the clock only after some seconds of one.
TEST(EngineStatusLine, SaysTheOutputLatencyAndTheCardsClock) {
	auto const endOf = [](std::optional<double> latency, std::optional<double> ppm) {
		std::string const line = deluq::statusLine({.longestGapCpuSeconds = 0.000012,
		                                            .latencySeconds = latency,
		                                            .longestLatencySeconds = 0.00704,
		                                            .cardPpm = ppm});
		return line.substr(line.find(" on CPU)"));
	};
	STRCMP_EQUAL(" on CPU)", endOf({}, {}).c_str());
	STRCMP_EQUAL(" on CPU); output latency 6.1 ms (7.0 at most)", endOf(0.00612, {}).c_str());
	STRCMP_EQUAL(" on CPU); output latency 6.1 ms (7.0 at most), sound card clock -12.3 ppm", endOf(0.00612, -12.34).c_str());
}

// A card at the wrong rate: in words, where no figure on the line has to be known to be bad.
TEST(EngineStatusLine, SaysInWordsThatTheCardPlaysAtTheWrongRate) {
	std::string const line = deluq::statusLine({.longestGapCpuSeconds = 0.000012,
	                                            .latencySeconds = 0.0079,
	                                            .longestLatencySeconds = 0.0089,
	                                            .cardPpm = -98530.0,
	                                            .wrongRate = "EVO4 plays 9.8 % slow: replug it",
	                                            .cardFrames = 128});
	STRCMP_CONTAINS("sound card clock -98530.0 ppm; SOUND CARD: EVO4 plays 9.8 % slow: replug it; card buffer 128 frames",
	                line.c_str());
}

// How near the sound card came to running dry (card_watch.h), with a card's own buffer to say it of: not for the null card.
TEST(EngineStatusLine, SaysHowNearTheCardCameToRunningDry) {
	auto const endOf = [](unsigned frames, host_audio::CardWatch::Figures const& watch) {
		std::string const line =
		    deluq::statusLine({.longestGapCpuSeconds = 0.000012, .cardFrames = frames, .cardWatch = watch});
		return line.substr(line.find(" on CPU)"));
	};
	STRCMP_EQUAL(" on CPU)", endOf(0, {.longestUs = 2840}).c_str());
	STRCMP_EQUAL(" on CPU); card buffer 96 frames, longest wait 2.84 ms (3 over 1.45 ms, 1 over 2.18), at least 71 frames left",
	             endOf(96, {.longestUs = 2840, .overTwo = 3, .overThree = 1, .leastHeld = 71}).c_str());
	STRCMP_EQUAL(" on CPU); card buffer 128 frames, longest wait 0.75 ms (0 over 1.45 ms, 0 over 2.18)",
	             endOf(128, {.longestUs = 751}).c_str());
}

// How long the card took over the sample clusters' reads (read_times.h), only when they are timed (DELUQ_CARD_READS=1).
TEST(EngineStatusLine, SaysHowLongTheCardsReadsTook) {
	auto const endOf = [](std::optional<host_card::ReadTimes::Figures> const& reads) {
		std::string const line = deluq::statusLine({.longestGapCpuSeconds = 0.000012, .cardReads = reads});
		return line.substr(line.find(" on CPU)"));
	};
	STRCMP_EQUAL(" on CPU)", endOf({}).c_str());
	STRCMP_EQUAL(" on CPU); no card reads", endOf(host_card::ReadTimes::Figures{}).c_str());
	STRCMP_EQUAL(" on CPU); 4 card reads, mean 15.05 ms, longest 60.00 ms (2 up to 0.1 ms, 1 up to 0.5, 1 over 50), 1 waited for",
	             endOf(host_card::ReadTimes::Figures{.count = 4,
	                                                 .totalUs = 60200,
	                                                 .longestUs = 60000,
	                                                 .waitedFor = 1,
	                                                 .spread = {2, 0, 1, 0, 0, 0, 0, 0, 1}})
	                 .c_str());
}

// DELUQ_CARD_FRAMES: 128 unless it is 96 or 64, for a test; anything else is refused in words, and 128.
TEST(EngineStatusLine, TheCardsBufferIsASettingWithThreeValues) {
	std::string refused;
	for (unsigned const frames : {128u, 96u, 64u}) {
		CHECK_EQUAL(frames, host_audio::cardFramesFrom(std::to_string(frames), refused));
		CHECK(refused.empty());
	}
	for (char const* setting : {"32", "100", "96 ", "0x60", "many", "-96"}) {
		CHECK_EQUAL(128u, host_audio::cardFramesFrom(setting, refused));
		CHECK_TEXT(refused.find(setting) != std::string::npos, setting);
	}
}

// How long the Push 2's commands held the engine's thread since the start (command_times.h), those kinds there were: the
// longest, how many and their mean. Worked by hand: 3 volumes in 0.000150 s are 50 us each.
TEST(EngineStatusLine, SaysHowLongTheCommandsHeldTheThread) {
	command_times::Times times{};
	times[size_t(command_times::What::volume)] = {.count = 3, .seconds = 0.00015, .longest = 0.00009};
	times[size_t(command_times::What::run)] = {.count = 2, .seconds = 0.0002, .longest = 0.00013};
	std::string const line = deluq::statusLine({.longestGapCpuSeconds = 0.000012, .commands = times});
	STRCMP_EQUAL(" on CPU); the longest a command held the engine's thread: volume 90 us (3, mean 50 us), a run 130 us (2, "
	             "mean 100 us)",
	             line.substr(line.find(" on CPU)")).c_str());
}

// Divisions by zero (host_divide.h) are said once there are any, with where the first was.
TEST(EngineStatusLine, SaysHowManyDivisionsByZeroThereWere) {
	std::string const line = deluq::statusLine({.longestGapCpuSeconds = 0.000012,
	                                            .dividedByZero = {.count = 12, .firstAt = 0x1a2b3c}});
	std::string const end = "(12 us on CPU); 12 integer divisions by zero, the first at 0x1a2b3c";
	CHECK(line.size() > end.size() && line.compare(line.size() - end.size(), end.size(), end) == 0);
}

// The engine running late: its own late count and the player's late periods, each with the period's new ones (the
// counts now less those at the period's start), the fewest samples queued and the near misses since the start, the
// period's highest direness (direnessMaxSinceMark: the instance marks at each period's start), and the culls since
// the start, with the period's new ones by path, then the voices they went after. Worked by hand: 5 engine late, 3 at
// the start, 2 new; 40 late periods, 10 at the start, 30 new; culls 1 hard + 4 soft + 1 under min = 6, 2 (soft) at the
// start, 4 new: 1 hard, 2 soft, 1 under min; voices 2 killed + 3 terminated + 6 released = 11.
TEST(EngineStatusLine, SaysWhenTheEngineRanLate) {
	engine_late::Counts before{.engineUnderruns = 3,
	                           .culls = {.soft = 2, .released = 2},
	                           .latePeriods = 10};
	engine_late::Counts now{.renders = 400000,
	                        .engineUnderruns = 5,
	                        .nearMisses = 17,
	                        .fewestQueued = 3,
	                        .direness = 2,
	                        .direnessMax = 14,
	                        .direnessMaxSinceMark = 9,
	                        .direnessRises = 4,
	                        .culls = {.hard = 1,
	                                  .soft = 4,
	                                  .underMin = 1,
	                                  .skipped = 8,
	                                  .killed = 2,
	                                  .terminated = 3,
	                                  .released = 6,
	                                  .audioClips = 1},
	                        .latePeriods = 40,
	                        .published = 400000};
	STRCMP_EQUAL("engine up 600 s: song playing, 0 underruns (0 new), worst audio call 2900 us, audio load 9.0 %; engine "
	             "late 5 (2 new), late periods 40 (30 new), fewest queued 3, near misses 17, direness max 9, culls 6 (4 "
	             "new: 1 hard, 2 soft, 1 under min), voices culled 11; longest gap between audio calls 0 us (0 us on "
	             "CPU)",
	             deluq::statusLine({.upSeconds = 600,
	                                .periodSeconds = 300,
	                                .songPlaying = true,
	                                .soundCardPlaying = true,
	                                .underruns = 0,
	                                .newUnderruns = 0,
	                                .worstCallSeconds = 0.0029,
	                                .audioSeconds = 27,
	                                .late = now,
	                                .lateBefore = before})
	                 .c_str());
}

// With no sound card the line says so: its figures are of an engine that renders nothing.
TEST(EngineStatusLine, SaysWhenThereIsNoSoundCard) {
	STRCMP_EQUAL("engine up 600 s: song stopped, no sound card, 0 underruns (0 new), worst audio call 20 us, audio "
	             "load 0.1 %; engine late 0 (0 new), late periods 0 (0 new), fewest queued 128, near misses 0, direness "
	             "max 0, culls 0 (0 new: 0 hard, 0 soft, 0 under min), voices culled 0; longest gap between audio calls 0 "
	             "us (0 us on CPU)",
	             deluq::statusLine({.upSeconds = 600,
	                                .periodSeconds = 300,
	                                .songPlaying = false,
	                                .soundCardPlaying = false,
	                                .underruns = 0,
	                                .newUnderruns = 0,
	                                .worstCallSeconds = 0.00002,
	                                .audioSeconds = 0.3})
	                 .c_str());
}

// The instance itself, on the firmware: the card's song, a fake sound card, no Push 2 and no HDMI mirror.
TEST_GROUP(DeluqInstance) {
	FakeCard card;
	Lines said;
	deluq::Config options() {
		return {.soundCard = card.card(), .log = said.log()};
	}
	/// An instance made, run for its config's time or until a stop, and stopped: its report.
	static deluq::Report play(deluq::Config const& config) {
		deluq::Instance instance(config);
		instance.run();
		return instance.stop();
	}
	// As HeadlessCleanStop's: a signal a test sent is taken before the stop is forgotten.
	void teardown() override {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		host_stop::reset();
	}
};

namespace {
/// Asks for a stop, as systemctl stop does, after this long.
std::thread sigtermAfter(std::chrono::milliseconds wait) {
	return std::thread([wait] {
		std::this_thread::sleep_for(wait);
		kill(getpid(), SIGTERM);
	});
}
void stopTheSong() {
	playbackHandler.endPlayback();
}
} // namespace

// With no time limit (the engine service's way), the instance plays until a stop is asked for, then stops cleanly: the
// song ended, the sound card closed, and an exit status of 0.
TEST(DeluqInstance, ItPlaysUntilAStopIsAskedFor) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	auto o = options();
	o.seconds = std::numeric_limits<double>::infinity();
	deluq::Instance instance(o);
	auto asker = sigtermAfter(std::chrono::milliseconds(600)); // once the song is loaded
	instance.run();
	asker.join();
	auto const result = instance.stop();
	CHECK(result.songLoaded);
	CHECK(result.soundCardStarted);
	CHECK(result.playing); // the song played until the stop
	CHECK(result.ran >= 0.5);
	CHECK(result.ran < 1.5);
	CHECK_FALSE(playbackHandler.isEitherClockActive()); // and the stop ended it
	CHECK_EQUAL(1, card.closes);
	CHECK_EQUAL(0, result.exitStatus());
}

// Given a time (HEADLESS_PLAY_SECONDS, as HeadlessPlayback runs it), it plays that long.
TEST(DeluqInstance, GivenATimeItPlaysThatLong) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	auto o = options();
	o.seconds = 0.4;
	auto const result = play(o);
	DOUBLES_EQUAL(0.4, result.ran, 0.1);
	CHECK(result.playing);
}

// The developer's test freeze (HEADLESS_FREEZE_AFTER) in an instance that resumes freezes, as deluq's: the firmware
// waits, and a stop ends the instance cleanly all the same, the Deluge's settings saved: here a save that failed (its
// folder was gone) before the freeze, which only the stop tries again (host_flash.h, close()).
TEST(DeluqInstance, AStopWhileTheFirmwareIsFrozenEndsItCleanly) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	auto o = options();
	o.push2Display = true; // the surface runner, which looks for a Push 2
	o.push2Midi = true;
	o.resumeFreezes = true;
	o.freezeAfterSeconds = 0.2;
	char name[] = "/tmp/deluq-freeze-XXXXXX";
	CHECK(mkdtemp(name) != nullptr);
	std::filesystem::path const folder = name;
	o.settingsFile = folder / "settings.flash";
	deluq::Instance instance(o);
	std::filesystem::remove(folder);
	FlashStorage::writeSettings();
	bool frozen = false;
	bool savedBeforeTheStop = true;
	std::thread asker([&] {
		for (int i = 0; i < 1000 && !frozen; i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
			frozen = popup_text::slot().read().kind == popup_text::Kind::freeze;
		}
		std::filesystem::create_directory(folder);
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		savedBeforeTheStop = std::filesystem::exists(o.settingsFile);
		kill(getpid(), SIGTERM);
	});
	double const ran = instance.run();
	asker.join();
	auto const result = instance.stop();
	bool const saved = std::filesystem::exists(o.settingsFile);
	std::filesystem::remove(o.settingsFile);
	std::filesystem::remove(folder);
	CHECK(frozen);
	CHECK_FALSE(savedBeforeTheStop);
	CHECK(saved);
	CHECK(ran < 6);
	CHECK(result.playing);
	CHECK_EQUAL(SIGTERM, result.stopSignal);
	CHECK_EQUAL(1, card.closes);
	CHECK_EQUAL(0, result.exitStatus());
}

// The song stopped (the Push 2's Play button) is an engine doing what it was told: the instance runs on, and ends with
// no failure. (HeadlessPlayback's own check that the song still played failed the run.)
TEST(DeluqInstance, ASongThatIsStoppedIsNoFailure) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	auto o = options();
	o.seconds = std::numeric_limits<double>::infinity();
	deluq::Instance instance(o);
	instance.run(0.1); // the song starts a slice or two after the card has opened
	CHECK(playbackHandler.isEitherClockActive());
	addOnceTask(&stopTheSong, 40, 0.2, "the test's stop", RESOURCE_NONE); // on the firmware's thread, as a press is
	auto asker = sigtermAfter(std::chrono::milliseconds(600));
	instance.run();
	asker.join();
	auto const result = instance.stop();
	CHECK_FALSE(result.playing);
	CHECK(result.ran >= 0.5); // it ran on after the song stopped
	CHECK_EQUAL(0, result.exitStatus());
}

// The engine's first renders, as the card opens, find it overloaded, having no others to go by. The song doesn't start so,
// with cheaper oscillators and filters for its first 2 s. (The card here plays nothing, so nothing renders, and no direness
// falls by itself.)
TEST(DeluqInstance, TheSongStartsWithNoDireness) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	auto o = options();
	deluq::Instance instance(o);
	AudioEngine::cpuDireness = 14;
	instance.run(0.1);
	CHECK(playbackHandler.isEitherClockActive());
	int const direness = AudioEngine::cpuDireness;
	AudioEngine::cpuDireness = 0;
	CHECK_EQUAL(0, direness);
}

// No EVO 4 at the start: the instance doesn't end (the service used to start again every 5 s). The firmware runs, the
// card is tried again, and the song starts playing once the card is there.
TEST(DeluqInstance, WithNoSoundCardItWaitsAndPlaysOnceTheCardIsThere) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	card.there = false;
	auto o = options();
	o.seconds = 1.0;
	o.soundCardRetrySeconds = 0.2;
	std::thread plugger([this] {
		std::this_thread::sleep_for(std::chrono::milliseconds(500));
		card.there = true;
	});
	auto const result = play(o);
	plugger.join();
	DOUBLES_EQUAL(1.0, result.ran, 0.15); // it ran the whole time, card or no card
	CHECK(card.opens >= 3);
	CHECK(result.soundCardStarted);
	CHECK(result.playing);
	CHECK_EQUAL(1, said.with("not there"));
	CHECK_EQUAL(1, said.with("found after"));
	CHECK_EQUAL(0, result.exitStatus());
}

namespace {
/// Play pressed while there is no sound card (the Push 2's Play button), with a setting of the song's playback that a
/// fresh start of it puts back (playback_handler.cpp, setupPlayback(): stopOutputRecordingAtLoopEnd false).
void playPressedWithASetting() {
	playbackHandler.setupPlaybackUsingInternalClock();
	playbackHandler.stopOutputRecordingAtLoopEnd = true;
}
} // namespace

// Play pressed while the instance waits for its card: the song plays as it was started; the card's coming doesn't
// start it again from the top (the setting the start left stays).
TEST(DeluqInstance, ASongPlayingWhenTheCardComesIsNotStartedAgain) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	card.there = false;
	auto o = options();
	o.seconds = 1.0;
	o.soundCardRetrySeconds = 0.2;
	deluq::Instance instance(o);
	addOnceTask(&playPressedWithASetting, 40, 0.1, "the test's play", RESOURCE_NONE); // on the firmware's thread
	std::thread plugger([this] {
		std::this_thread::sleep_for(std::chrono::milliseconds(500));
		card.there = true;
	});
	instance.run();
	plugger.join();
	auto const result = instance.stop();
	bool const kept = playbackHandler.stopOutputRecordingAtLoopEnd;
	playbackHandler.stopOutputRecordingAtLoopEnd = false;
	CHECK(result.soundCardStarted);
	CHECK(result.playing);
	CHECK(kept);
}

// A run that must have its card (HeadlessPlayback, a test of the card) ends at once without one, and says it didn't
// start.
TEST(DeluqInstance, ARunThatDoesNotWaitEndsAtOnceWithNoSoundCard) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	card.there = false;
	auto o = options();
	o.seconds = 5;
	o.waitForSoundCard = false;
	auto const result = play(o);
	CHECK_FALSE(result.soundCardStarted);
	CHECK(result.ran < 0.5);
	CHECK_EQUAL(1, card.opens);
}

// Every period (300 s on the board; 0.2 s here) the instance logs one status line.
TEST(DeluqInstance, ItLogsAStatusLineEveryPeriod) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	auto o = options();
	o.seconds = 0.9;
	o.logEverySeconds = 0.2;
	auto const result = play(o);
	int const lines = said.with("engine up ");
	CHECK(lines >= 3);
	CHECK(lines <= 4);
	CHECK_EQUAL(lines, said.with("song playing, 0 underruns (0 new), worst audio call "));
	CHECK_EQUAL(lines, (int)result.statusLines);
}

// And none before the first period is over: a short run logs no status line.
TEST(DeluqInstance, ARunShorterThanThePeriodLogsNoStatusLine) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	auto o = options();
	o.seconds = 0.3;
	auto const result = play(o);
	CHECK_EQUAL(0, said.with("engine up "));
	CHECK_EQUAL(0, (int)result.statusLines);
}

TEST_GROUP(UsbMidiReport){};

// The stop report says what USB MIDI out's writer last was (real-time, or ordinary and why), with how often the spin
// guard made it ordinary: the way to see it on the board after a run.
TEST(UsbMidiReport, TheReportSaysWhatTheMidiWriterWas) {
	deluq::Report report;
	report.songLoaded = true;
	report.config.usbMidi = true;
	report.usbMidiFound = 4;
	report.usbMidiWriter = "ordinary (the engine's thread isn't real-time)";
	report.usbMidiWriterGivenUp = 2;
	std::string const text = report.text();
	CHECK(text.find("usb midi out: 4 ports found, 0 gone, 0 messages dropped (a port's buffer full); MIDI writer "
	                "ordinary (the engine's thread isn't real-time), given up by the spin guard 2 times\n")
	      != std::string::npos);
}

TEST_GROUP(EngineLateReport){};

// The stop report says what the engine-late counters came to over the whole run: the engine's own late count and the
// renders it is of, the player's late periods, the fewest queued and the near misses, the highest direness and its
// rises, then the culls by path and the voices each way. Worked by hand: culls 1 hard + 4 soft + 1 under min = 6;
// voices 2 killed + 3 terminated + 6 released = 11.
TEST(EngineLateReport, TheReportSaysWhatTheEngineLateCountersCameTo) {
	deluq::Report report;
	report.songLoaded = true;
	report.late = {.renders = 400000,
	               .engineUnderruns = 5,
	               .nearMisses = 17,
	               .fewestQueued = 3,
	               .direness = 2,
	               .direnessMax = 14,
	               .direnessMaxSinceMark = 9,
	               .direnessRises = 4,
	               .culls = {.hard = 1,
	                         .soft = 4,
	                         .underMin = 1,
	                         .skipped = 8,
	                         .killed = 2,
	                         .terminated = 3,
	                         .released = 6,
	                         .audioClips = 1},
	               .latePeriods = 40,
	               .published = 400000};
	std::string const text = report.text();
	CHECK(text.find("engine late: 5 of 400000 renders started after the codec had played all that was queued, 40 "
	                "periods played before the engine rendered them, fewest queued 3 of 128, 17 near misses; direness "
	                "max 14, risen from 0 4 times\n")
	      != std::string::npos);
	CHECK(text.find("culls: 6 (1 hard, 4 soft, 1 under min voices), 8 skipped (culling bypassed); voices culled 11 (2 "
	                "killed, 3 terminated, 6 released), 1 tried on an audio clip\n")
	      != std::string::npos);
}
