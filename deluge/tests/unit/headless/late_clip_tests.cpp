// A sample read finishes just after the audio clip needs it. Where does the sound come back?
#include "sampled_song.h"
#include "saved_midway.h" // DeluQ patch 0166
#include "codec_ring.h"
#include "dsp/timestretch/time_stretcher.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample.h"
#include "model/sample/sample_cluster.h"
#include "model/voice/voice_sample.h"
#include "playback/mode/session.h"

using namespace sampled_song;

namespace {
constexpr size_t kPeriod = host_audio::Period::kFrames;
constexpr int kTicks = 192; // One second at 120 BPM
enum class Start { Song, Launch, Wrap, Instant, WrapWithTail };
enum class Read { First, Second, Streamed };

// Stop exactly at a tick or a cluster boundary. A render can be shorter than a period.
void renderTo(Heard& heard, size_t end, bool serviceCard = true) { // DeluQ patch 0166
	while (heard.left.size() < end) {
		if (serviceCard) {
			CHECK(offline_render::readWhatWasAskedFor());
		}
		for (auto frame : offline_render::window(std::min(kPeriod, end - heard.left.size()))) {
			heard.left.push_back(offline_render::toCodec(frame.l, AudioEngine::masterVolumeAdjustmentL) / 2147483648.0);
		}
	}
}

// The holder already has both clusters for an untrimmed clip. Force a reread of just one.
// For the offset start, take the real pending read off the queue.
struct HeldRead {
	Cluster& cluster;
	Priority priority = ClusterPriority::kSampleStart;
	explicit HeldRead(Cluster& wanted) : cluster(wanted) {
		if (cluster.loaded) {
			cluster.loaded = false;
		}
		else {
			CriticalSectionGuard guard;
			auto const pending = audioFileManager.loadingQueue.take(&cluster, guard);
			CHECK(pending.has_value());
			priority = *pending;
		}
		cluster.addReason(); // The read can outlive the voice
	}
	~HeldRead() {
		{
			CriticalSectionGuard guard;
			audioFileManager.loadingQueue.enqueueCluster(cluster, priority, guard);
		}
		offline_render::readWhatWasAskedFor();
		audioFileManager.removeReasonFromCluster(cluster, "late clip test");
	}
};

// At native pitch either head can reach the next cluster first. A hop can also take it back a cluster.
size_t framesBefore(Cluster& target, SampleLowLevelReader const& head) {
	if (head.clusters[1] != &target) {
		return kPeriod;
	}
	auto const bytes = head.reassessmentLocation - head.currentPlayPos;
	CHECK(bytes >= 0 && bytes % 2 == 0);
	return bytes / 2; // Mono, 16 bits
}

void reachSecond(Heard& heard, AudioClip& clip, Cluster& target, size_t end) {
	while (heard.left.size() < end) {
		auto* voice = clip.voiceSample;
		CHECK(voice && !voice->cache);
		size_t left = framesBefore(target, *voice);
		auto* stretch = voice->timeStretcher;
		if (stretch && stretch->playHeadStillActive[PLAY_HEAD_OLDER]) {
			left = std::min(left, framesBefore(target, stretch->olderPartReader));
		}
		if (!left) {
			return;
		}
		renderTo(heard, heard.left.size() + std::min(kPeriod, left));
	}
	FAIL("Neither head reached the second cluster");
}

AudioClip* loadClip(int bpm, bool launch, bool tail, bool trimmed) {
	// 64 frames into cluster 1. The holder starts 150 frames early, so it claims 0 and 1, leaving 2 to stream.
	int const offset = trimmed ? (Cluster::size - 44) / 2 + 64 : 0; // 44-byte WAV header
	static int streamed = 0; // A fresh file so the read cannot be cached
	std::string const name = trimmed ? "LSTR" + std::to_string(++streamed) : tail ? "LATETAIL" : "LATECLIP";
	auto path = putWav(name, trimmed || tail ? 2 : 1, [offset](double t, int) {
		double const pos = t - offset / kRate;
		return 0.5 * std::sin(2 * M_PI * (pos < 0.5 ? 400 : pos < 1 ? 800 : 1200) * pos);
	});
	SongFile song(bpm);
	song.audioClip(path, offset, offset + 44100, kTicks, "pitchSpeedIndependent=\"1\"", "", !launch);
	if (launch) {
		song.synth("type=\"sine\"", "", SongFile::row(60, {}), kTicks); // Silent clock for the launch
	}
	loadSong(song);
	auto* first = currentSong->sessionClips.getClipAtIndex(0);
	CHECK(first && first->type == ClipType::AUDIO);
	auto* clip = static_cast<AudioClip*>(first);
	CHECK(clip->sampleHolder.audioFile);
	for (int i : {0, 1}) {
		auto* pinned = clip->sampleHolder.clustersForStart[i];
		CHECK(pinned && pinned->loaded && pinned->numReasonsToBeLoaded > 0);
		LONGS_EQUAL(i, pinned->clusterIndex);
	}
	LONGS_EQUAL(offset, clip->sampleHolder.startPos);
	return clip;
}

void play(Start start, Read read, int bpm, int periods) {
	if (noRealCard() || Cluster::size != 32768) {
		return;
	}
	bool const instant = start == Start::Instant;
	bool const launch = start == Start::Launch || instant;
	bool const tail = start == Start::WrapWithTail;
	bool const trimmed = read == Read::Streamed;
	auto* clip = loadClip(bpm, launch, tail, trimmed);
	auto* sample = static_cast<Sample*>(clip->sampleHolder.audioFile);
	size_t const loop = Heard::at(120.0 / bpm);
	size_t const at = start == Start::Song || instant ? 0 : loop;
	Playing playing;
	Heard heard;
	if (start == Start::Launch) {
		renderTo(heard, loop / 2);
		session.toggleClipStatus(clip, nullptr, false, 0);
		CHECK(clip->armState != ArmState::OFF);
	}
	renderTo(heard, instant ? loop / 8 + 64 : at);
	if (launch) {
		IS_SILENT(heard, 0.01, heard.left.size() / kRate);
		CHECK(!currentSong->isClipActive(clip));
	}
	if (start == Start::Wrap || tail) {
		SOUNDS_AS(800, heard, 0.75, 0.9);
	}

	int const index = trimmed ? 2 : read == Read::Second ? 1 : 0;
	if (read != Read::First) {
		if (instant) {
			session.toggleClipStatus(clip, nullptr, true, 0);
		}
		renderTo(heard, heard.left.size() + kPeriod);
		CHECK(clip->voiceSample);
		CHECK((clip->voiceSample->timeStretcher != nullptr) == (bpm != 120));
	}
	auto* target = sample->clusters.getElement(index)->cluster;
	CHECK(target);
	CHECK_EQUAL(!trimmed, target->loaded);
	size_t due;
	{
		HeldRead hold(*target);
		if (instant && read == Read::First) {
			session.toggleClipStatus(clip, nullptr, true, 0);
			CHECK(clip->doingLateStart);
		}
		if (read != Read::First) {
			reachSecond(heard, *clip, *target, at + loop);
			SOUNDS_AS(400, heard, at / kRate + 0.2, at / kRate + 0.3);
		}
		due = heard.left.size();
		renderTo(heard, due + periods * kPeriod);
		CHECK(!target->loaded);
		// DeluQ patch 0166: no tail from the previous pass, even at a wrap.
		if (read == Read::First && periods) {
			CHECK(clip->voiceSample && clip->doingLateStart && !clip->maySetupCache);
			IS_SILENT(heard, (due + (start == Start::Wrap || tail)) / kRate, heard.left.size() / kRate);
		}
	}
	CHECK(target->loaded);
	size_t const back = heard.left.size();
	renderTo(heard, back + kPeriod);
	CHECK(currentSong->isClipActive(clip));
	int const pos = clip->voiceSample ? clip->voiceSample->getPlaySample(sample, &clip->guide) : -1;
	int const expected = clip->sampleHolder.startPos + std::lround((back + kPeriod - at) * bpm / 120.0);
	// A hop syncs to the render's start. A fresh start loses only the rounding of samples per tick.
	int const tolerance = bpm != 120 && !periods && read != Read::First ? kPeriod : 12;
	renderTo(heard, at + loop + 11025);
	double const next = (at + loop) / kRate;
	SOUNDS_AS(400, heard, next + 0.05, next + 0.2);
	double const level = heard.rms(back / kRate, next);
	size_t end = at + loop;
	while (end > due && std::abs(heard.left[end - 1]) < 1e-4) {
		--end;
	}
	double const from = (back + kPeriod) / kRate;
	double const early = heard.hz(from, from + 0.05);
	double const resumed = heard.rms(from, from + 0.02);
	std::ostringstream result;
	result << "due at " << due - at << ", back at " << back - at << ", sample " << pos << " expected " << expected
	       << ", RMS to wrap " << level << ", first 50 ms " << early << " Hz, audible through frame " << end - due
	       << " after the boundary";
	CHECK_TEXT(resumed > 0.01 && std::abs(pos - expected) <= tolerance, result.str().c_str());
	// Check pitch beyond the first stretch crossfade.
	SOUNDS_AS(400, heard, from + 0.06, from + 0.1);
	SOUNDS_AS(800, heard, at / kRate + 0.75, at / kRate + 0.9);
}
} // namespace

TEST_GROUP(LateClip){};

// Zero finishes just in time. Each delay runs even if another fails.
#define CHECK_READ(start, read, bpm, n) \
	TEST(LateClip, start##read##At##bpm##After##n) { play(Start::start, Read::read, bpm, n); }
#define DELAYS(start, read, bpm) \
	CHECK_READ(start, read, bpm, 0) \
	CHECK_READ(start, read, bpm, 1) \
	CHECK_READ(start, read, bpm, 4) \
	CHECK_READ(start, read, bpm, 20)

DELAYS(Song, First, 120)
DELAYS(Song, Second, 120)
DELAYS(Launch, First, 120)
DELAYS(Launch, Second, 120)
DELAYS(Wrap, First, 120)
DELAYS(Wrap, Second, 120)
DELAYS(Song, First, 100)
DELAYS(Song, Second, 100)
DELAYS(Launch, First, 100)
DELAYS(Launch, Second, 100)
DELAYS(Wrap, First, 100)
DELAYS(Wrap, Second, 100)
DELAYS(Instant, First, 120)
DELAYS(Instant, First, 100)
DELAYS(Instant, Second, 120)
DELAYS(Instant, Second, 100)
DELAYS(WrapWithTail, First, 120)
DELAYS(WrapWithTail, First, 100) // DeluQ patch 0166
DELAYS(Song, Streamed, 120)
DELAYS(Song, Streamed, 100)

// DeluQ patch 0166: stall the whole queue from the first streamed read through the missed boundary and beyond.
namespace {
void longStall(int bpm, double clusters, int bits = 16) {
	if (noRealCard() || Cluster::size != 32768) {
		return;
	}
	static int serial = 0;
	int const bytes = 2 * bits / 8;
	int const offset = (Cluster::size - 44) / bytes + 64;
	auto path = putWav("STALL" + std::to_string(++serial), 3, sine(400), {.bits = bits, .channels = 2});
	loadSong(SongFile(bpm).audioClip(path, offset, offset + 88200, 2 * kTicks, "pitchSpeedIndependent=\"1\""));
	auto& clip = saved_midway::audioClip(0);
	auto* sample = static_cast<Sample*>(clip.sampleHolder.audioFile);
	Playing playing;
	Heard heard;
	renderTo(heard, kPeriod);
	auto* second = sample->clusters.getElement(2)->cluster;
	CHECK(second && !second->loaded);
	CHECK(clip.voiceSample && (clip.voiceSample->timeStretcher != nullptr) == (bpm != 120));
	while (clip.voiceSample && !clip.doingLateStart && heard.left.size() < 22050) {
		renderTo(heard, heard.left.size() + kPeriod, false);
	}
	CHECK(clip.voiceSample && clip.doingLateStart);
	POINTERS_EQUAL(second, clip.voiceSample->clusters[0]);
	size_t const due = heard.left.size();
	size_t const back = due + std::lround(clusters * Cluster::size / bytes * 120 / bpm);
	if (clusters > 3) {
		// DeluQ patch 0166: the prefetch ends at 4. Once the clock reaches 7, pin just that request.
		CHECK(sample->clusters.getElement(4)->cluster);
		POINTERS_EQUAL(nullptr, sample->clusters.getElement(7)->cluster);
		renderTo(heard, back - 10 * kPeriod, false);
		auto* wanted = sample->clusters.getElement(7)->cluster;
		CHECK(wanted && !wanted->loaded);
		LONGS_EQUAL(1, wanted->numReasonsToBeLoaded);
		renderTo(heard, back, false);
		CHECK(clip.voiceSample && clip.doingLateStart);
		POINTERS_EQUAL(wanted, clip.voiceSample->clusters[0]);
		LONGS_EQUAL(1, wanted->numReasonsToBeLoaded);
		POINTERS_EQUAL(nullptr, sample->clusters.getElement(5)->cluster);
		POINTERS_EQUAL(nullptr, sample->clusters.getElement(6)->cluster);
		POINTERS_EQUAL(nullptr, sample->clusters.getElement(8)->cluster);
	}
	else {
		renderTo(heard, back, false);
	}
	IS_SILENT(heard, (due + kPeriod) / kRate, back / kRate);
	// Allow one window to request a cluster beyond the prefetch, then one to play it.
	renderTo(heard, back + 2 * kPeriod);
	CHECK(clip.voiceSample && !clip.doingLateStart);
	int const expected = offset + std::lround(heard.left.size() * bpm / 120.0);
	int const pos = clip.voiceSample->getPlaySample(sample, &clip.guide);
	CHECK(std::abs(pos - expected) <= kPeriod);
	renderTo(heard, back + 11025);
	SOUNDS_AS(400, heard, back / kRate + 0.01, back / kRate + 0.23);
}
} // namespace

TEST(LateClip, LongStallOneAndAHalfNative) { longStall(120, 1.5); }
TEST(LateClip, LongStallOneAndAHalfStretched) { longStall(100, 1.5); }
TEST(LateClip, LongStallThreeNative) { longStall(120, 3); }
TEST(LateClip, LongStallThreeStretched) { longStall(100, 3); }
TEST(LateClip, LongStallPastPrefetchNative) { longStall(120, 5.5, 24); }
TEST(LateClip, LongStallPastPrefetchStretched) { longStall(100, 5.5, 24); }

// DeluQ patch 0166: a missing cluster across many wraps. Stopping must give back the reader's reason.
TEST(LateClip, ShortClipStoppedWhileWaiting) {
	if (noRealCard() || Cluster::size != 32768) {
		return;
	}
	loadSong(SongFile(120).audioClip(putWav("LATES", 0.125, sine(400)), 0, 5513, 24));
	auto& clip = saved_midway::audioClip(0);
	Cluster& first = *clip.sampleHolder.clustersForStart[0];
	auto const pinned = first.numReasonsToBeLoaded;
	auto const voices = AudioEngine::VoiceSamplePool::get().size();
	Playing playing;
	{
		HeldRead hold(first);
		playing.render(0.01);
		auto* voice = clip.voiceSample;
		CHECK(voice && clip.doingLateStart);
		for (int i = 0; i < 20; ++i) {
			playing.render(0.125);
			POINTERS_EQUAL(voice, clip.voiceSample);
			LONGS_EQUAL(pinned + 2, first.numReasonsToBeLoaded);
		}
		playing.stop();
		POINTERS_EQUAL(nullptr, clip.voiceSample);
	}
	LONGS_EQUAL(pinned, first.numReasonsToBeLoaded);
	LONGS_EQUAL(voices, AudioEngine::VoiceSamplePool::get().size());
	IS_SILENT(playing.heard, 0.01, 2.5);
}

TEST(LateClip, DeletedWhileWaitingForTheSecondCluster) {
	if (noRealCard() || Cluster::size != 32768) {
		return;
	}
	auto* clip = loadClip(100, true, false, false);
	Playing playing;
	playing.render(0.1);
	session.toggleClipStatus(clip, nullptr, true, 0);
	playing.render(0.1);
	auto* sample = static_cast<Sample*>(clip->sampleHolder.audioFile);
	sample->addReason(); // The held read outlives the clip
	{
		HeldRead hold(*clip->sampleHolder.clustersForStart[1]);
		playing.render(0.3);
		CHECK(clip->voiceSample && clip->doingLateStart && !clip->voiceSample->timeStretcher);
		auto const reasons = hold.cluster.numReasonsToBeLoaded;
		auto const stretchers = AudioEngine::TimeStretcherPool::get().size();
		for (int i = 0; i < 3; ++i) {
			playing.render(1.2);
			CHECK(clip->voiceSample && clip->doingLateStart);
			LONGS_EQUAL(reasons, hold.cluster.numReasonsToBeLoaded);
			LONGS_EQUAL(stretchers, AudioEngine::TimeStretcherPool::get().size());
		}
		currentSong->setInputTickScaleClip(nullptr);
		sessionView.removeClip(clip);
		LONGS_EQUAL(1, currentSong->sessionClips.getNumElements());
	}
	sample->removeReason("late clip test");
	playing.render(1.5);
	IS_SILENT(playing.heard, 4.15, 5.59);
}

// DeluQ patch 0166: compare adjacent samples at the same crest of the 400 Hz tone.
TEST(LateClip, RejoiningIsNoSharperThanAnInstantLaunch) {
	if (noRealCard() || Cluster::size != 32768) {
		return;
	}
	for (int bpm : {120, 100}) {
		auto const step = [bpm](bool instant) {
			auto* clip = loadClip(bpm, instant, false, false);
			size_t const back = 19983 * 120 / bpm;
			Playing playing;
			Heard heard;
			renderTo(heard, kPeriod);
			if (instant) {
				renderTo(heard, back);
				session.toggleClipStatus(clip, nullptr, true, 0);
			}
			else {
				HeldRead hold(*clip->sampleHolder.clustersForStart[1]);
				renderTo(heard, back);
				CHECK(clip->voiceSample && clip->doingLateStart);
			}
			renderTo(heard, back + 2 * kPeriod);
			CHECK(heard.rms(back / kRate, heard.left.size() / kRate) > 0.01);
			double largest = 0;
			for (size_t i = back; i < heard.left.size(); ++i) {
				largest = std::max(largest, std::abs(heard.left[i] - heard.left[i - 1]));
			}
			return largest;
		};
		double const launch = step(true);
		CHECK_COMPARE(step(false), <=, launch);
	}
}

TEST(LateClip, NormalEndBeforeTheLoopDoesNotRetry) {
	if (noRealCard() || Cluster::size != 32768) {
		return;
	}
	loadSong(SongFile(120).audioClip(putWav("LATEEND", 0.25, sine(400)), 0, 44100, kTicks));
	auto& clip = saved_midway::audioClip(0);
	Playing playing;
	playing.render(0.75);
	SOUNDS_AS(400, playing.heard, 0.05, 0.2);
	IS_SILENT(playing.heard, 0.3, 0.7);
	POINTERS_EQUAL(nullptr, clip.voiceSample);
}

TEST(LateClip, ReversedThroughTheSecondCluster) {
	if (noRealCard() || Cluster::size != 32768) {
		return;
	}
	loadSong(SongFile(120).audioClip(putWav("LATER", 1, sine(400)), 0, 44100, kTicks, "reversed=\"1\""));
	auto& clip = saved_midway::audioClip(0);
	Playing playing;
	playing.render(0.1);
	{
		HeldRead hold(*clip.sampleHolder.clustersForStart[1]);
		playing.render(0.2);
		CHECK(clip.voiceSample && clip.doingLateStart);
	}
	playing.render(0.2);
	SOUNDS_AS(400, playing.heard, 0.31, 0.49);
	CHECK(clip.voiceSample);
	LONGS_EQUAL(1, clip.voiceSample->clusters[0]->clusterIndex);
}

namespace {
enum class Capture { Track, Overdub, Resample };

void missDuring(Capture capture) {
	if (noRealCard() || Cluster::size != 32768) {
		return;
	}
	MainLoop loop;
	auto path = putWav("LATETK", 1, sine(400));
	if (capture == Capture::Overdub) {
		loadSong(saved_midway::aSong(path, 44100, kTicks, "Looper/FX"));
	}
	else {
		SongFile song(120);
		song.audioClip(path, 0, 44100, kTicks);
		if (capture == Capture::Track) {
			song.audioClip("", 0, 0, kTicks, "isArmedForRecording=\"1\"",
			               "mode=\"Sampler\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\"");
		}
		loadSong(song);
	}
	if (capture == Capture::Resample) {
		playbackHandler.playButtonPressed(0);
		CHECK(audioRecorder.beginOutputRecording());
	}
	else {
		saved_midway::record();
	}
	loop.run(0.2);
	auto& source = saved_midway::audioClip(capture == Capture::Overdub ? 1 : 0);
	auto* recorder = capture == Capture::Resample ? audioRecorder.recorder : saved_midway::audioClip().recorder;
	CHECK(recorder);
	{
		HeldRead hold(*source.sampleHolder.clustersForStart[1]);
		loop.run(0.23);
		CHECK(source.voiceSample && source.doingLateStart);
	}
	loop.run(0.2);
	CHECK(source.voiceSample && !source.doingLateStart);
	CHECK(recorder->numSamplesCaptured > 0.6 * kRate);
	if (capture == Capture::Resample) {
		audioRecorder.endRecordingSoon();
	}
	else {
		saved_midway::endWithTheLoop(saved_midway::audioClip());
		loop.run(0.5);
		LONGS_EQUAL(44100, saved_midway::audioClip().sampleHolder.getDurationInSamples(true));
	}
	saved_midway::stop(loop);
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
}
} // namespace

TEST(LateClip, RecordingAnotherTrack) { missDuring(Capture::Track); }
TEST(LateClip, OverdubbingInPlace) { missDuring(Capture::Overdub); }
TEST(LateClip, ResamplingTheOutput) { missDuring(Capture::Resample); }

// DeluQ patch 0166: cluster 2 has no memory yet. Resume in 1, then stream through 2.
TEST(LateClip, TrimmedStartWithoutLookahead) {
	if (noRealCard() || Cluster::size != 32768) {
		return;
	}
	auto* clip = loadClip(100, false, false, true);
	auto* sample = static_cast<Sample*>(clip->sampleHolder.audioFile);
	Playing playing;
	Heard heard;
	{
		HeldRead hold(*clip->sampleHolder.clustersForStart[1]);
		renderTo(heard, kPeriod);
		CHECK(clip->voiceSample && clip->doingLateStart);
	}
	renderTo(heard, 2 * kPeriod);
	CHECK(clip->voiceSample && !clip->doingLateStart);
	POINTERS_EQUAL(nullptr, sample->clusters.getElement(2)->cluster);
	renderTo(heard, 26000);
	SOUNDS_AS(400, heard, 0.05, 0.3);
	SOUNDS_AS(400, heard, 0.46, 0.55);
}

// DeluQ patch 0166: transposition normally allows a cache.
TEST(LateClip, FailedStartDoesNotCacheAPartialPass) {
	if (noRealCard() || Cluster::size != 32768) {
		return;
	}
	loadSong(SongFile(120).audioClip(putWav("LATEX", 1, sine(400)), 0, 44100, kTicks,
	                                 "transpose=\"12\" pitchSpeedIndependent=\"1\""));
	auto& clip = saved_midway::audioClip(0);
	Playing playing;
	Heard heard;
	{
		HeldRead hold(*clip.sampleHolder.clustersForStart[0]);
		renderTo(heard, kPeriod);
		CHECK(clip.voiceSample && clip.doingLateStart && !clip.voiceSample->cache);
	}
	renderTo(heard, 16000);
	CHECK(clip.voiceSample && !clip.voiceSample->cache);
	SOUNDS_AS(800, heard, 0.05, 0.3);
}
