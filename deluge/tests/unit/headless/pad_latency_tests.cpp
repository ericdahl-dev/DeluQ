// The pad latency measurement (pad_latency_run.h; docs/benchmarks/pad-latency.md) on the whole way a pad hit goes, with its own song: in
// simulated time, where only the waits count and no code takes any, and as deluq runs it, in real time on the null
// card. How long it takes on the board only the board can say.
// PAD_LATENCY_HITS: how many hits in simulated time, for figures worth quoting (100).
#include "CppUTest/TestHarness.h"
#include "card_by_hand.h"
#include "headless_env.h"
#include "host_stop.h"
#include "midi_in.h"
#include "note_repeat_engine.h"
#include "pad_latency_run.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "pic_pads.h"
#include "pump_pace.h"
#include "sampled_song.h"
#include "scheduler_api.h"
#include "simulated_time.h"
#include "surface_link.h"
#include "model/voice/voice.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <utility>
#undef printf

namespace {
/// Whether there are a card and the song's file (a run on the board has only the program); the song is then on the card.
bool putSongOnCard() {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return false;
	}
	std::ifstream file(PAD_LATENCY_SONG, std::ios::binary);
	if (!file) {
		printf("pad latency: %s isn't here: not run\n", PAD_LATENCY_SONG);
		return false;
	}
	std::string const text{std::istreambuf_iterator<char>(file), {}};
	sampled_song::mountTheCard();
	sampled_song::writeCardFile(pad_latency::kSong, text.data(), text.size());
	return true;
}

/// The surface runner's thread, in simulated time: the whole pump and the reads between, at the runner's own pace
/// (pump_pace.h), a pump taking 0.1 ms.
class SimulatedRunner : surface::Push2Io, surface::MidiInSink {
public:
	SimulatedRunner(SimulatedTime& time, pad_latency::Run& run)
	    : time_(time), probe_(run.probe()), port_(run.port(nullptr)), link_(*this) {
		time_.alongside([this] { return step(); });
	}
	~SimulatedRunner() override { time_.alongside(nullptr); }

private:
	/// What the runner does at this moment: how long until the next, in seconds.
	double step() {
		surface::PumpPace::Time const now(SimulatedTime::nanoseconds());
		auto const [what, atMost] = pace_.next(now);
		if (what == surface::PumpPace::Do::pump) {
			read();
			link_.pump();
			pace_.pumped(now + std::chrono::microseconds(100));
			return 1e-4;
		}
		std::chrono::nanoseconds const untilBytes(probe_.untilBytes());
		if (what == surface::PumpPace::Do::wait && untilBytes == untilBytes.zero()) {
			read();
			link_.sendToFirmware();
			pace_.read(now);
			return 0;
		}
		auto const rest = what == surface::PumpPace::Do::wait ? std::min(atMost, untilBytes) : atMost;
		return double(rest.count()) / 1e9;
	}
	void read() {
		uint8_t bytes[256];
		while (size_t const n = port_->read(bytes)) {
			parser_.feed({bytes, n}, *this);
		}
	}
	void send(surface::MidiMessage /*message*/) override {}
	void sendSysex(std::span<uint8_t const> /*message*/) override {}
	void message(surface::MidiMessage message) override { link_.fromPush(message); }
	void sysex(std::span<uint8_t const> /*message*/) override {}

	SimulatedTime& time_;
	pad_latency::Probe& probe_;
	surface::PumpPace pace_;
	std::unique_ptr<surface::MidiPort> port_;
	surface::MidiInParser parser_;
	surface::Link link_;
};

double meanMs(pad_latency::Result const& result, pad_latency::Nanos pad_latency::Hit::*from,
              pad_latency::Nanos pad_latency::Hit::*to) {
	double sum = 0;
	for (auto const& hit : result.hits) {
		sum += double(hit.*to - hit.*from) / 1e6;
	}
	return sum / double(result.hits.size());
}

/// Which way a pad's press goes: Note view's, or over the PIC link, as in every other view (here with only that half of note
/// repeat's task, pic_pads.h, so the surface takes no view for Note view).
enum class Way { noteView, picLink };

/// The measurement in simulated time.
pad_latency::Result simulated(unsigned hits, Way way, bool notesAtOnce = false, bool wholePeriods = false) {
	sampled_song::loadSong(pad_latency::kSong);
	bool const soundedAtOnce = std::exchange(Voice::soundsAtOnce, notesAtOnce);
	uint32_t const codecPeriod = std::exchange(AudioEngine::codecPeriod, wholePeriods ? 32 : 0);
	pad_latency::Result result;
	{
		std::optional<pad_latency::Run> run;
		CardByHand card;
		SimulatedTime time([&card] { card.takePeriod(); });
		run.emplace(hits, std::string(), &SimulatedTime::nanoseconds);
		int8_t picPads = -1;
		if (way == Way::noteView) {
			note_repeat::install();
		}
		else {
			picPads = addRepeatingTask(&pic_pads::poll, 10, 0.0005, 0.001, 0.002, "PIC pads", RESOURCE_NONE);
		}
		{
			SimulatedRunner const runner(time, *run);
			playbackHandler.setupPlaybackUsingInternalClock();
			time.run(0.5);
			run->probe().begin();
			for (unsigned i = 0; i < hits && !run->probe().done(); i++) {
				time.run(0.6); // the longest one hit can take
			}
			if (!run->probe().done()) {
				printf("%s", run->probe().result().text().c_str());
				FAIL("the hits didn't all come and go");
			}
		}
		if (way == Way::noteView) {
			note_repeat::uninstall();
		}
		else {
			removeTask(picPads);
		}
		playbackHandler.endPlayback();
		time.run(0.1);
		result = run->probe().result();
	}
	Voice::soundsAtOnce = soundedAtOnce;
	AudioEngine::codecPeriod = codecPeriod;
	printf("\n%s, notes at once %d, whole periods %d, in simulated time:\n%s",
	       way == Way::noteView ? "Note view" : "the PIC link", notesAtOnce, wholePeriods, result.text().c_str());
	return result;
}
} // namespace

TEST_GROUP(PadLatencyRun) {
	void teardown() override {
		host_stop::reset();
		if (std::getenv("HEADLESS_CARD") != nullptr) { // the song view again, for the tests after
			sampled_song::loadSong(sampled_song::SongFile());
		}
	}
};

// What lets the probe tell a hit's note: nothing of the song on the right.
TEST(PadLatencyRun, ItsSongPlaysOnTheLeftAlone) {
	if (!putSongOnCard()) {
		return;
	}
	sampled_song::loadSong(pad_latency::kSong);
	sampled_song::Playing song;
	song.render(4.0);
	double left = 0;
	double right = 0;
	for (size_t i = 0; i < song.heard.left.size(); i++) {
		left = std::max(left, std::abs(song.heard.left[i]));
		right = std::max(right, std::abs(song.heard.right[i]));
	}
	printf("its song's peak: left %.1f dBFS, right %.1f dBFS\n", 20 * std::log10(left), 20 * std::log10(right));
	CHECK(left > 0.0001);
	CHECK(right < pad_latency::Probe::kSound / 2147483648.0);
}

TEST(PadLatencyRun, EveryHitIsHeardAndEachStepWaitsAsItsCodeSays) {
	if (!putSongOnCard()) {
		return;
	}
	using pad_latency::Hit;
	unsigned const hits = unsigned(envSeconds("PAD_LATENCY_HITS", 100));
	auto const today = simulated(hits, Way::noteView);
	CHECK_EQUAL(hits, today.hits.size());
	for (Hit const& hit : today.hits) {
		CHECK(hit.read >= hit.arrived && hit.read - hit.arrived <= 1'100'000);       // the reads' least distance, a pump
		CHECK(hit.firmware >= hit.read && hit.firmware - hit.read < 2'500'000);      // note repeat's task: 2 ms at most
		CHECK(hit.rendered >= hit.firmware && hit.taken >= hit.rendered);
		CHECK(hit.taken - hit.firmware < 8'000'000);                                 // two renders and the ring
	}
	// Worked out from the engine's rules: 3.57 ms from the engine having a note to the ring giving it out
	// (docs/benchmarks/render-lengths.md), and 2.85 with notes at once.
	double const engine = meanMs(today, &Hit::firmware, &Hit::taken);
	CHECK(engine > 2.8 && engine < 5.0);
	auto const atOnce = simulated(hits, Way::noteView, true);
	CHECK_EQUAL(hits, atOnce.hits.size());
	CHECK(meanMs(atOnce, &Hit::firmware, &Hit::taken) < engine - 0.3);
	if (std::getenv("PAD_LATENCY_HITS") != nullptr) { // the other two, for the figures
		simulated(hits, Way::noteView, false, true);
		simulated(hits, Way::noteView, true, true);
	}
}

TEST(PadLatencyRun, APadOverThePicLinkIsTakenWithinAMillisecondOrSo) {
	if (!putSongOnCard()) {
		return;
	}
	using pad_latency::Hit;
	unsigned const hits = unsigned(envSeconds("PAD_LATENCY_HITS", 100));
	auto const result = simulated(hits, Way::picLink);
	CHECK_EQUAL(hits, result.hits.size());
	for (Hit const& hit : result.hits) {
		CHECK(hit.firmware >= hit.read && hit.firmware - hit.read < 2'500'000); // the task's 2 ms at most
	}
	CHECK(meanMs(result, &Hit::read, &Hit::firmware) < 1); // 2.5 when only the firmware's own task took it
}

TEST(PadLatencyRun, DeluqMeasuresOnTheNullCardAndStops) {
	if (!putSongOnCard()) {
		return;
	}
	deluq::Instance instance({.audioDevice = "null",
	                          .seconds = 60,
	                          .share = "/nowhere",
	                          .recordingsFolder = "/nowhere",
	                          .padLatencyHits = 20});
	double const ran = instance.run();
	auto const& report = instance.stop();
	printf("\n%s", report.padLatency.c_str());
	CHECK(report.songLoaded);
	CHECK(ran < 50); // it stopped itself: 1 s of song, then 20 hits
	CHECK(report.config.share.empty() && report.config.recordingsFolder.empty());
	CHECK(report.text().find("pad to sound") != std::string::npos);
	CHECK_EQUAL(0, report.exitStatus());
}

TEST(PadLatencyRun, ACardWithoutItsSongIsRefused) {
	if (!putSongOnCard()) {
		return;
	}
	CHECK_EQUAL(FR_OK, f_unlink(pad_latency::kSong));
	std::string said;
	deluq::Instance instance({.audioDevice = "null",
	                          .log = [&said](std::string const& line) { said += line; },
	                          .padLatencyHits = 20});
	CHECK_EQUAL(0, int(instance.run()));
	CHECK_EQUAL(1, instance.stop().exitStatus());
	CHECK(said.find("a card of its own") != std::string::npos);
}
