// The engine's own clock steered from outside, as Ableton Link will need it (docs/studies/outputs-and-link.md, section 2,
// "way 2"): the first tick put on a sample to come, the ticks then moved a sample at a time while a song plays, and the
// tempo changed in small steps. What plays must follow to the sample, and nothing else may notice. No Link here: a
// stand-in for its session (Session), and what a clock steerer would do with the engine's variables (move()).
//
// This leans on two variables of the engine's rather than on a promised interface: PlaybackHandler's timeLastTimerTickBig
// and timeNextTimerTickBig. So these tests are also what tells us, at an upstream sync, that their meaning changed.
//
// LINK_CLOCK_SECONDS: how much of the song each test plays (10 without it). 600, at 20 moves a second all one way, moves
// a song by 12,000 samples: more than an hour of two crystals 50 parts in a million apart (7,938).
#include "sampled_song.h"
#include "card_by_hand.h"
#include "headless_env.h"
#include "model/clip/audio_clip.h"
#include "model/clip/instrument_clip.h"
#include "model/voice/voice.h"
#include "modulation/params/param_manager.h"
#include "modulation/params/param_set.h"
#include "modulation/patch/patch_cable_set.h"
#include "processing/engines/voice_culling.h"
#include "processing/sound/sound_instrument.h"
#include "scheduler_api.h"
#include "simulated_time.h"
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace sampled_song;
namespace params = deluge::modulation::params;

namespace {
constexpr int kBar = 384;           // ticks
constexpr int k16th = 24;
constexpr int kMoveEvery = 44100 / 20;
constexpr int kFirstTickIn = 30011; // samples from Play to the first tick: about two thirds of a second

double songSeconds() {
	return envSeconds("LINK_CLOCK_SECONDS", 10);
}
double perTick() {
	return (double)currentSong->timePerTimerTickBig / 4294967296.0;
}

/// Moves the song's ticks this many samples later (or earlier): the timer ticks, then what is scheduled between them,
/// as Song::setTimePerTimerTick() schedules it again. Between two renders, on the firmware's thread.
void move(int samples) {
	uint64_t const by = (uint64_t)((int64_t)samples * 4294967296);
	playbackHandler.timeNextTimerTickBig += by;
	if (playbackHandler.nextTimerTickScheduled == 0) {
		return; // before the first tick there is no last one, and nothing else is scheduled
	}
	playbackHandler.timeLastTimerTickBig += by;
	playbackHandler.scheduleSwungTick();
}
/// Whether the ticks can be moved this many samples now. Not a tick due at once: earlier, it would be in the past and
/// play late; later, the engine would render a window of one sample before it.
bool canMove(int samples) {
	auto const in = [](uint32_t due) { return (int32_t)(due - AudioEngine::audioSampleTimer); };
	int const least = std::max(1, 1 - samples);
	return in((uint32_t)(playbackHandler.timeNextTimerTickBig >> 32)) >= least
	       && (!playbackHandler.swungTickScheduled || in(playbackHandler.scheduledSwungTickTime) >= least);
}

/// Where the ticks should be, worked out apart from the engine, in samples since Play: from a sample on, each tick at an
/// origin (where tick 0 would be) and so many samples a tick. The stand-in for Link's session.
class Timeline {
public:
	Timeline(double firstTick, double samplesPerTick) : stretches_{{0, firstTick, samplesPerTick}} {}
	void moved(double now, int samples) {
		stretches_.push_back({now, stretches_.back().origin + samples, stretches_.back().perTick});
	}
	void tempo(double now, double samplesPerTick) {
		stretches_.push_back({now, now - tickAt(now) * samplesPerTick, samplesPerTick});
	}
	[[nodiscard]] double tickAt(double now) const { return (now - stretches_.back().origin) / stretches_.back().perTick; }
	/// The sample of a tick, asked for in rising order: by the last stretch that began before it was due.
	double timeOf(double tick) {
		while (reading_ + 1 < stretches_.size() && in(reading_, tick) >= stretches_[reading_ + 1].from) {
			reading_++;
		}
		return in(reading_, tick);
	}
	[[nodiscard]] double samplesPerTick() const { return stretches_.back().perTick; }

private:
	struct Stretch {
		double from;
		double origin;
		double perTick;
	};
	[[nodiscard]] double in(size_t i, double tick) const { return stretches_[i].origin + tick * stretches_[i].perTick; }
	std::vector<Stretch> stretches_;
	size_t reading_ = 0;
};

/// The samples at which a sound starts, louder than a threshold after this many samples that weren't, and the last loud
/// sample before each such silence.
class Onsets {
public:
	Onsets(int32_t threshold, int quiet) : threshold_(threshold), quiet_(quiet), silentFor_(quiet) {}
	void hear(int32_t sample, uint32_t at) {
		if (std::abs((int64_t)sample) > threshold_) {
			if (silentFor_ >= quiet_) {
				times.push_back(at);
			}
			silentFor_ = 0;
		}
		else {
			if (++silentFor_ == quiet_) {
				ends.push_back(at - quiet_);
			}
		}
	}
	std::vector<uint32_t> times;
	std::vector<uint32_t> ends; ///< ends[i]: of what started at times[i]

private:
	int32_t threshold_;
	int quiet_;
	int silentFor_;
};

/// The loaded song, played from its start and rendered offline (offline_render.h), its first tick put this many samples
/// after Play. Only its onsets are kept, so ten minutes fit.
class PlayedSong {
public:
	explicit PlayedSong(int firstTickIn, Onsets onsets = {0, 64}) : onsets(std::move(onsets)) {
		AudioEngine::audioRoutineLocked = true;
		currentSong->lastClipInstanceEnteredStartPos = -1;
		jcong = 380116160;
		playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
		start_ = AudioEngine::audioSampleTimer;
		move(firstTickIn);
	}
	~PlayedSong() {
		playbackHandler.endPlayback();
		for (int i = 0; i < 400; i++) {
			offline_render::window();
		}
		AudioEngine::audioRoutineLocked = false;
	}
	PlayedSong(PlayedSong const&) = delete;
	PlayedSong& operator=(PlayedSong const&) = delete;

	[[nodiscard]] uint32_t now() const { return AudioEngine::audioSampleTimer - start_; }
	/// between: what the host does between two renders.
	void play(double seconds, std::function<void()> const& between = [] {}) {
		uint32_t const until = now() + (uint32_t)(seconds * kRate);
		while (now() < until) {
			between();
			if (!offline_render::readWhatWasAskedFor()) {
				FAIL("the card's reads never ended");
			}
			uint32_t at = now();
			for (StereoSample const& sample : offline_render::window()) {
				onsets.hear(sample.l, at++);
			}
		}
	}
	Onsets onsets;

private:
	uint32_t start_;
};

/// Moves the ticks by one sample, 20 times a second.
class Nudger {
public:
	Nudger(PlayedSong& song, Timeline& timeline, int by) : song_(song), timeline_(timeline), by_(by) {}
	void operator()() {
		if (by_ != 0 && song_.now() >= next_ && song_.now() > timeline_.timeOf(0) && canMove(by_)) {
			move(by_);
			timeline_.moved(song_.now(), by_);
			moved += by_;
			next_ = song_.now() + kMoveEvery;
		}
	}
	int moved = 0;

private:
	PlayedSong& song_;
	Timeline& timeline_;
	int by_;
	uint32_t next_ = kMoveEvery;
};

struct Errors {
	double least = 1e9;
	double most = -1e9;
	double last = 0;
	size_t count = 0;
	void add(double error) {
		least = std::min(least, error);
		most = std::max(most, error);
		last = error;
		count++;
	}
};
/// How far each onset is from its tick, in samples; tickOf: the nth onset's.
Errors errorsOf(std::vector<uint32_t> const& onsets, Timeline& timeline, std::function<double(size_t)> const& tickOf,
                double offset = 0) {
	Errors errors;
	for (size_t i = 0; i < onsets.size(); i++) {
		// A tick is due at the whole sample its place is in.
		errors.add(onsets[i] - std::floor(timeline.timeOf(tickOf(i)) + offset + 1e-6));
	}
	return errors;
}
void say(char const* what, int by, int moved, Errors const& e) {
	printf("%s, moved %d a time, %d in all: %d, %.1f to %.1f samples off, the last %.1f\n", what, by, moved, (int)e.count,
	            e.least, e.most, e.last);
}

std::string sixteenths(int pitch) {
	std::vector<std::pair<int, int>> notes;
	for (int i = 0; i < kBar / k16th; i++) {
		notes.emplace_back(i * k16th, 6);
	}
	return SongFile::row(pitch, notes);
}
InstrumentClip& firstClip() {
	return *static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
}
SoundInstrument& firstSynth() {
	return *static_cast<SoundInstrument*>(firstClip().output);
}
constexpr char const* kSaw = "type=\"saw\" transpose=\"0\" cents=\"0\" retrigPhase=\"0\"";
} // namespace

TEST_GROUP(LinkClock) {
	bool const atOnce = std::exchange(Voice::soundsAtOnce, true); // as deluq plays: a note's sound starts on its tick
	void teardown() override { Voice::soundsAtOnce = atOnce; }
};

// Every note on its sample, straight and swung, whichever way the ticks are moved.
TEST(LinkClock, NotesFollowTheTicksToTheSample) {
	for (int const swing : {0, 17}) {
		for (int const by : {0, 1, -1}) {
			mountTheCard();
			loadSong(SongFile(120).synth(kSaw, "", sixteenths(60)));
			currentSong->swingAmount = swing;
			currentSong->swingInterval = 6; // 16ths
			PlayedSong song(kFirstTickIn);
			Timeline timeline(kFirstTickIn, perTick());
			Nudger nudger(song, timeline, by);
			song.play(songSeconds(), std::ref(nudger));
			Errors const errors = errorsOf(song.onsets.times, timeline, [&](size_t i) {
				return i % 2 == 0 ? i * k16th : (i - 1) * k16th + k16th * (50 + swing) / 50.0;
			});
			say(swing ? "swung 16ths" : "16ths", by, nudger.moved, errors);
			CHECK((double)errors.count > (songSeconds() - 1) * 8 - 2);
			CHECK(errors.least >= 0);
			CHECK(errors.most <= 8);
			CHECK(errors.most - errors.least <= 1);
		}
	}
}

TEST(LinkClock, TheArpeggiatorFollows) {
	for (int const by : {0, 1, -1}) {
		mountTheCard();
		loadSong(SongFile(120).synth(kSaw, "", SongFile::row(60, {{0, kBar}})));
		ArpeggiatorSettings& arp = firstClip().arpSettings;
		arp.mode = ArpMode::ARP;
		arp.preset = ArpPreset::UP;
		arp.numOctaves = 1;
		arp.syncLevel = SYNC_LEVEL_16TH;
		double const period = arp.getTicksPerPeriod();
		PlayedSong song(kFirstTickIn);
		Timeline timeline(kFirstTickIn, perTick());
		Nudger nudger(song, timeline, by);
		song.play(songSeconds(), std::ref(nudger));
		Errors const errors = errorsOf(song.onsets.times, timeline, [&](size_t i) { return i * period; });
		say("arpeggio", by, nudger.moved, errors);
		CHECK(errors.count > 10);
		CHECK(errors.least >= 0);
		CHECK(errors.most <= 8);
	}
}

// A synced LFO's phase against where the ticks are, in samples of its period.
TEST(LinkClock, ASyncedLfoFollows) {
	for (int const by : {0, 1, -1}) {
		mountTheCard();
		loadSong(SongFile(120).synth(kSaw, "", SongFile::row(60, {{0, kBar}})));
		SoundInstrument& synth = firstSynth();
		synth.lfoConfig[LFO1_ID].syncLevel = SYNC_LEVEL_4TH;
		synth.lfoConfig[LFO1_ID].waveType = LFOType::SAW;
		double const period = 3 << (SYNC_LEVEL_256TH - SYNC_LEVEL_4TH);
		auto& cables = *firstClip().paramManager.getPatchCableSet(); // to the pan: an LFO that moves nothing stands still
		cables.patchCables[0].setup(PatchSource::LFO_GLOBAL_1, params::LOCAL_PAN, 1 << 28);
		cables.numPatchCables = 1;
		synth.setupPatchingForAllParamManagers(currentSong);
		PlayedSong song(kFirstTickIn);
		Timeline timeline(kFirstTickIn, perTick());
		Nudger nudger(song, timeline, by);
		song.play(1.5, std::ref(nudger));
		double first = 0;
		bool started = false;
		Errors errors;
		song.play(songSeconds(), [&] {
			nudger();
			double const is = synth.globalLFO1.phase / 4294967296.0;
			double const off = is - timeline.tickAt(song.now()) / period;
			if (!started) {
				first = off;
				started = true;
			}
			errors.add(std::remainder(off - first, 1.0) * period * timeline.samplesPerTick());
		});
		say("synced LFO", by, nudger.moved, errors);
		CHECK(errors.most <= 8); // of a period of 44,100
		CHECK(errors.least >= -8);
	}
}

// A synced delay's echoes stay where they are with a clock left alone. Heard is the end of each note's first echo, not its
// start: a delay just woken plays its first echo from a render's start (Delay::process() changes buffers once a render), so
// that echo lacks up to a render's length at its front, by where the renders fall. A note every 4 bars, so the last one's
// echoes have died away and the delay has gone to sleep.
TEST(LinkClock, ASyncedDelaysEchoesComeWhenTheyDid) {
	constexpr int kRound = 4 * kBar;
	double aloneEnds = 0;
	for (int const by : {0, 1, -1}) {
		mountTheCard();
		std::string text = SongFile(120).synth(kSaw, "", SongFile::row(60, {{0, 6}}), kRound).text();
		std::string const dry = "delayFeedback=\"0x80000000\"";
		text.replace(text.find(dry), dry.size(), "delayRate=\"0x00000000\" delayFeedback=\"0xC0000000\"");
		writeCardFile("SONGS/LINKDLAY.XML", text.data(), text.size());
		loadSong(std::string("SONGS/LINKDLAY.XML"));
		firstSynth().delay.syncLevel = SYNC_LEVEL_8TH; // half a second here
		firstSynth().delay.pingPong = false;
		PlayedSong song(kFirstTickIn, {1 << 14, 400});
		Timeline timeline(kFirstTickIn, perTick());
		Nudger nudger(song, timeline, by);
		song.play(songSeconds(), std::ref(nudger));
		// Each note's first echo: the first onset after it.
		std::vector<double> echoes;
		Errors ends;
		size_t i = 0;
		for (int n = 0; i < song.onsets.times.size(); n++) {
			double const note = std::floor(timeline.timeOf(n * kRound) + 1e-6);
			while (i < song.onsets.times.size() && song.onsets.times[i] < note + 1000) {
				i++;
			}
			if (i < song.onsets.times.size() && song.onsets.times[i] < note + kRound * timeline.samplesPerTick()) {
				echoes.push_back(song.onsets.times[i] - note);
				if (i < song.onsets.ends.size()) {
					ends.add(song.onsets.ends[i] - note);
				}
			}
			if (note > song.now()) {
				break;
			}
		}
		Errors errors;
		CHECK(!echoes.empty());
		for (double const echo : echoes) {
			errors.add(echo - echoes[0]);
		}
		if (by == 0) {
			aloneEnds = ends.last;
		}
		say("first echo", by, nudger.moved, errors);
		printf("  it ends %.1f to %.1f samples after its note\n", ends.least, ends.most);
		CHECK((double)echoes.size() > songSeconds() / 8 - 1);
		CHECK(errors.most - errors.least <= 2);
		// The note's own end is a tick, and may have moved by one.
		CHECK(ends.count > 0);
		CHECK(ends.least >= aloneEnds - 2);
		CHECK(ends.most <= aloneEnds + 2);
	}
}

namespace {
/// Two seconds, a bar at 120 BPM: a short tone a tenth of a second into each beat.
std::string clicks() {
	return putWav("CLICKS", 2, [](double t, int) {
		double const into = std::fmod(t, 0.5) - 0.1;
		return into >= 0 && into < 0.03 ? 0.8 * std::cos(2 * M_PI * 1000 * into) : 0.0;
	});
}
Errors loopErrors(double bpm, char const* linked, int by, int firstTickIn, char const* what) {
	loadSong(SongFile(bpm).audioClip(clicks(), 0, 2 * 44100, kBar, linked));
	PlayedSong song(firstTickIn, {1 << 20, 4000});
	Timeline timeline(firstTickIn, perTick());
	Nudger nudger(song, timeline, by);
	song.play(songSeconds(), std::ref(nudger));
	double const beat = kBar / 4.0;
	double const offset = beat * timeline.samplesPerTick() * 0.2;
	Errors const errors = errorsOf(song.onsets.times, timeline, [&](size_t i) { return i * beat; }, offset);
	say(what, by, nudger.moved, errors);
	return errors;
}
constexpr char const* kIndependent = "pitchSpeedIndependent=\"1\"";
constexpr char const* kLinkedToPitch = "pitchSpeedIndependent=\"0\"";
} // namespace

// A loop starts on the first tick, however long after Play that is, and starts again on the moved tick each time it comes
// round: so it is never further off than what the ticks have moved since. One that is time-stretched is where it is with a
// clock left alone, to the 7.8 ms the engine lets a loop drift.
TEST(LinkClock, AudioLoopsFollow) {
	if (noRealCard()) {
		return;
	}
	constexpr double kEnginesOwn = 44100 >> 7; // AudioClip::render()
	for (int const firstTickIn : {0, kFirstTickIn}) {
		Errors alone;
		for (int const by : {0, 1, -1}) {
			double const inABar = std::abs(by) * 2.4 * kRate / kMoveEvery + 2;
			for (Errors const& errors : {loopErrors(120, kIndependent, by, firstTickIn, "loop at its own tempo"),
			                             loopErrors(120, kLinkedToPitch, by, firstTickIn, "loop, speed with pitch"),
			                             loopErrors(100, kLinkedToPitch, by, firstTickIn, "loop slowed, speed with pitch")}) {
				CHECK((double)errors.count > songSeconds() * 1.5 - 3);
				CHECK(errors.least >= -inABar);
				CHECK(errors.most <= inABar);
			}
			Errors const stretched = loopErrors(100, kIndependent, by, firstTickIn, "loop stretched");
			if (by == 0) {
				alone = stretched;
			}
			CHECK((double)stretched.count > songSeconds() * 1.5 - 3);
			CHECK(stretched.least >= alone.least - kEnginesOwn);
			CHECK(stretched.most <= alone.most + kEnginesOwn);
		}
	}
}

// The tempo 2 % up over a bar, in 40 steps. Each step rounds the ticks to whole samples, so the steps alone lose up to a
// sample each, for good; a steerer that moves the ticks a sample every 10 ms at most, while they are off, wins it back.
TEST(LinkClock, ATempoChangeSpreadOverABarKeepsItsPlace) {
	for (bool const steered : {false, true}) {
		mountTheCard();
		loadSong(SongFile(120).synth(kSaw, "", sixteenths(60)));
		PlayedSong song(kFirstTickIn);
		Timeline session(kFirstTickIn, perTick());
		int steps = 0;
		int moved = 0;
		uint32_t nextMove = 0;
		song.play(songSeconds(), [&] {
			double const tick = session.tickAt(song.now());
			if (steps < 40 && tick >= kBar + steps * kBar / 40.0) {
				steps++;
				double const bpm = 120 * (1 + 0.02 * steps / 40);
				session.tempo(song.now(), kRate * 60 / (bpm * 96));
				currentSong->setBPM((float)bpm, false);
			}
			if (!steered || tick < 1 || song.now() < nextMove) {
				return;
			}
			double const last = (int32_t)((uint32_t)(playbackHandler.timeLastTimerTickBig >> 32) - AudioEngine::audioSampleTimer)
			                    + (uint32_t)playbackHandler.timeLastTimerTickBig / 4294967296.0;
			double const engineTick = playbackHandler.lastTimerTickActioned - last / perTick();
			double const ahead = (engineTick - session.tickAt(song.now())) * perTick(); // samples
			int const by = ahead > 0.75 ? 1 : ahead < -0.75 ? -1 : 0;
			if (by != 0 && canMove(by)) {
				move(by);
				moved += by;
				nextMove = song.now() + 441;
			}
		});
		CHECK_EQUAL(40, steps);
		Errors const errors = errorsOf(song.onsets.times, session, [](size_t i) { return i * k16th; });
		say(steered ? "16ths over a tempo change, steered" : "16ths over a tempo change, not steered", 0, moved, errors);
		CHECK(errors.count > 40);
		CHECK(errors.least >= (steered ? -10 : -41));
		CHECK(errors.most <= 3);
		CHECK(!steered || std::abs(errors.last) <= 1);
	}
}

// The whole firmware, its main loop playing to a card's pace in simulated time: the ticks moved from a task. Each note is
// heard on its sample, no voice is culled, no period is late.
TEST(LinkClock, InTheMainLoopNothingNotices) {
	mountTheCard();
	SongFile file(120);
	for (int const pitch : {48, 55, 60, 64, 67, 72}) {
		file.synth(kSaw, "", sixteenths(pitch));
	}
	loadSong(file);
	std::vector<int32_t> heard;
	CardByHand card;
	SimulatedTime time([&] { card.takePeriod(&heard); });
	time.run(2.5); // the ring full, no direness left
	AudioEngine::cpuDireness = 0;
	AudioEngine::resetRenderHeadroom();
	auto const culls = [] {
		auto const& counts = AudioEngine::cullCounts;
		return counts.soft + counts.hard + counts.underMin;
	};
	auto const cullsBefore = culls();
	static uint32_t start;
	static Timeline* timeline;
	static int by;
	static int moves;
	static int direness;
	heard.clear();
	currentSong->lastClipInstanceEnteredStartPos = -1;
	playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
	start = AudioEngine::audioSampleTimer;
	move(kFirstTickIn);
	Timeline ticks(kFirstTickIn, perTick());
	timeline = &ticks;
	by = 1;
	moves = direness = 0;
	TaskID const task = addRepeatingTask(
	    [] {
		    direness = std::max<int>(direness, AudioEngine::cpuDireness);
		    double const now = AudioEngine::audioSampleTimer - start;
		    if (now > kFirstTickIn + 1 && canMove(by)) {
			    move(by);
			    timeline->moved(now, by);
			    moves++;
		    }
	    },
	    40, 0.05, 0.05, 0.06, "the clock steerer", RESOURCE_NONE);
	double const seconds = std::min(songSeconds(), 60.0);
	time.run(seconds / 2);
	by = -1;
	time.run(seconds / 2);
	removeTask(task);
	playbackHandler.endPlayback();
	Onsets onsets(1 << 20, 300); // over the dither
	int32_t peak = 0;
	for (size_t i = 0; i < heard.size(); i += 2) {
		peak = std::max(peak, heard[i]);
		onsets.hear(heard[i], (uint32_t)(i / 2));
	}
	printf("  peak %d, %d onsets, the first at %d\n", (int)peak, (int)onsets.times.size(),
	       onsets.times.empty() ? -1 : (int)onsets.times[0]);
	Errors const errors = errorsOf(onsets.times, ticks, [](size_t i) { return i * k16th; });
	say("in the main loop", 1, moves, errors);
	printf("  direness %d, culls %u, fewest queued %u\n", direness, (unsigned)(culls() - cullsBefore),
	            (unsigned)AudioEngine::renderHeadroom.minQueued);
	CHECK_EQUAL(0, direness);
	CHECK_EQUAL(0, culls() - cullsBefore);
	CHECK((double)errors.count > (seconds - 1) * 8 - 2);
	CHECK(errors.most - errors.least <= 1);
}
