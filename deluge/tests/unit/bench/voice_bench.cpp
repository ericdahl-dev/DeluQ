// The voice benchmark (voice_bench.h): the scenarios built as the firmware builds a new synth, and the steps.
#include "voice_bench.h"
#include "engine_late.h"
#include "host_audio.h"
#include "host_audio_null.h"
#include "host_main.h"
#include "host_realtime.h"

#include "definitions_cxx.hpp"
#include "memory/general_memory_allocator.h"
#include "model/clip/instrument_clip.h"
#include "model/model_stack.h"
#include "model/song/song.h"
#include "model/voice/voice.h"
#include "modulation/params/param.h"
#include "modulation/params/param_manager.h"
#include "modulation/params/param_set.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_instrument.h"
#include "storage/storage_manager.h"
#include "util/functions.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <new>
#include <sstream>
#include <unistd.h>

extern Song* currentSong;

// audio_engine.cpp's own, which its header doesn't declare.
namespace AudioEngine {
void renderAudio(size_t numSamples);
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine

namespace params = deluge::modulation::params;

namespace voice_bench {
namespace {
// A synth's voices play the same 48 notes, MIDI 36 to 83 (C2 to B5), one each, whatever N is: a voice's pitch never
// depends on how many there are, and N never reaches the extremes of the range, where the oscillators cost differently.
constexpr int kNotesPerSynth = 48;
constexpr int kFirstNote = 36;
// The note-ons go in this many at a time, a short slice of the main loop apart: as many as one render may start
// (kMaxVoiceStartsPerRender, audio_engine.cpp), so the starts don't pile up as a burst the engine reads as load.
constexpr int kNoteOnsAtATime = 4;
constexpr double kStaggerSeconds = 0.003;
constexpr int kVelocity = 100;
constexpr double kSlice = 0.1;         // the main loop's slice, between which the bench looks at the voices

double now() {
	timespec t{};
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

template <typename T, typename... Args>
T* create(Args&&... args) {
	void* memory = GeneralMemoryAllocator::get().allocMaxSpeed(sizeof(T));
	return memory != nullptr ? new (memory) T(std::forward<Args>(args)...) : nullptr;
}

void setParam(ParamManager& paramManager, int param, int32_t value) {
	paramManager.getPatchedParamSet()->params[param].setCurrentValueBasicForSetup(value);
}

// One scenario's outputs, in the current song: synths, as many as its voices need.
struct Setup {
	Scenario scenario;
	std::vector<SoundInstrument*> synths;
	std::vector<InstrumentClip*> synthClips;
	int capacity = 0; // voices it can play now
	bool failed = false;

	std::vector<Sound*> sounds() const { return {synths.begin(), synths.end()}; }
};

alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> stackMemory;

ModelStackWithThreeMainThings* synthStack(SoundInstrument* synth, InstrumentClip* clip) {
	return setupModelStackWithSong(stackMemory.data(), currentSong)
	    ->addTimelineCounter(clip)
	    ->addOtherTwoThingsButNoNoteRow(synth, &clip->paramManager);
}

// A new synth and its clip, as a new song's first clip gets one (Song::ensureAtLeastOneSessionClip(), instruments.h).
bool addSynth(Setup& setup) {
	Song* song = currentSong;
	ParamManagerForTimeline synthParams;
	auto* synth = static_cast<SoundInstrument*>(StorageManager::createNewInstrument(OutputType::SYNTH, &synthParams));
	if (synth == nullptr) {
		return false;
	}
	synth->setupAsBlankSynth(&synthParams);
	auto* clip = create<InstrumentClip>(song);
	if (clip == nullptr) {
		return false;
	}
	clip->loopLength = 96;
	if (song->sessionClips.insertClipAtIndex(clip, song->sessionClips.getNumElements()) != Error::NONE
	    || clip->setAudioInstrument(synth, song, true, &synthParams) != Error::NONE) {
		return false;
	}
	song->addOutput(synth);
	synth->setActiveClip(setupModelStackWithSong(stackMemory.data(), song)->addTimelineCounter(clip),
	                     PgmChangeSend::NEVER);

	ParamManager& p = clip->paramManager;
	synth->maxVoiceCount = 255;
	// Every voice held at full level until the bench lets go, and gone at once then.
	setParam(p, params::LOCAL_ENV_0_ATTACK, std::numeric_limits<int32_t>::min());
	setParam(p, params::LOCAL_ENV_0_SUSTAIN, std::numeric_limits<int32_t>::max());
	setParam(p, params::LOCAL_ENV_0_RELEASE, std::numeric_limits<int32_t>::min());
	switch (setup.scenario) {
	case Scenario::Raw:
	case Scenario::Filtered:
		// Two saws, no supersaw: the new synth's supersaw renders only on ARM (supersaw.cpp), and the table must
		// compare with the PC's.
		synth->sources[0].oscType = OscType::SAW;
		synth->sources[1].oscType = OscType::SAW;
		if (setup.scenario == Scenario::Raw) {
			synth->lpfMode = FilterMode::OFF;
			synth->hpfMode = FilterMode::OFF;
		}
		else {
			// Both running: Sound::render() runs the LPF while its frequency is under 0x7FFFFFD2, the HPF while its
			// frequency is above the minimum. Resonance on both.
			synth->lpfMode = FilterMode::TRANSISTOR_24DB;
			synth->hpfMode = FilterMode::HPLADDER;
			setParam(p, params::LOCAL_LPF_FREQ, getParamFromUserValue(params::LOCAL_LPF_FREQ, 25));
			setParam(p, params::LOCAL_LPF_RESONANCE, getParamFromUserValue(params::LOCAL_LPF_RESONANCE, 20));
			setParam(p, params::LOCAL_HPF_FREQ, getParamFromUserValue(params::LOCAL_HPF_FREQ, 10));
			setParam(p, params::LOCAL_HPF_RESONANCE, getParamFromUserValue(params::LOCAL_HPF_RESONANCE, 10));
		}
		break;
	case Scenario::Fm:
		// FM mode turns both filters off, as the firmware does when one switches a synth to FM.
		synth->setSynthMode(SynthMode::FM, song);
		setParam(p, params::LOCAL_MODULATOR_0_VOLUME, getParamFromUserValue(params::LOCAL_MODULATOR_0_VOLUME, 25));
		setParam(p, params::LOCAL_MODULATOR_1_VOLUME, getParamFromUserValue(params::LOCAL_MODULATOR_1_VOLUME, 25));
		break;
	}
	synth->doneReadingFromFile();
	setup.synths.push_back(synth);
	setup.synthClips.push_back(clip);
	setup.capacity += kNotesPerSynth;
	return true;
}

int heldVoices(Setup const& setup, int* lpf = nullptr, int* hpf = nullptr) {
	int held = 0;
	for (Sound* sound : setup.sounds()) {
		for (auto const& voice : sound->voices()) {
			if (voice->envelopes[0].state < EnvelopeStage::RELEASE) {
				held++;
				if (lpf != nullptr && voice->filterSet.isLPFOn()) {
					(*lpf)++;
				}
				if (hpf != nullptr && voice->filterSet.isHPFOn()) {
					(*hpf)++;
				}
			}
		}
	}
	return held;
}

int16_t const kMpe[kNumExpressionDimensions] = {0, 0, 0};

void noteOn(Setup& setup, int voice) {
	int const s = voice / kNotesPerSynth;
	setup.synths[s]->sendNote(synthStack(setup.synths[s], setup.synthClips[s]), true,
	                          kFirstNote + voice % kNotesPerSynth, kMpe, 0, kVelocity, 0, 0, 0);
}

void allOff(Setup& setup, int voices) {
	for (int voice = 0; voice < voices && voice < setup.capacity; voice++) {
		int const s = voice / kNotesPerSynth;
		setup.synths[s]->sendNote(synthStack(setup.synths[s], setup.synthClips[s]), false,
		                          kFirstNote + voice % kNotesPerSynth, kMpe, 0, 64, 0, 0, 0);
	}
	for (Sound* sound : setup.sounds()) {
		sound->killAllVoices();
	}
}

// What the audio routine hooks record (host_main.h), on the firmware's thread.
struct Recording {
	bool timing = false;          // record each call's time
	std::vector<float> took;      // seconds
	std::vector<uint16_t> rendered;
	uint32_t timerBefore = 0;
	double noteOnAt = 0;
	int direnessMax = 0;
	double direnessFirst = -1;
};
Recording recording;

void beforeRoutine() {
	recording.timerBefore = AudioEngine::audioSampleTimer;
}
void afterRoutine(double took) {
	if (AudioEngine::cpuDireness > 0) {
		recording.direnessMax = std::max<int>(recording.direnessMax, AudioEngine::cpuDireness);
		if (recording.direnessFirst < 0) {
			recording.direnessFirst = now() - recording.noteOnAt;
		}
	}
	if (recording.timing && recording.took.size() < recording.took.capacity()) {
		recording.took.push_back((float)took);
		recording.rendered.push_back((uint16_t)(AudioEngine::audioSampleTimer - recording.timerBefore));
	}
}

double percentile(std::vector<double> values, double fraction) {
	if (values.empty()) {
		return 0;
	}
	std::sort(values.begin(), values.end());
	size_t const at = std::min(values.size() - 1, (size_t)std::ceil(fraction * (double)values.size()) - 1);
	return values[at];
}
} // namespace

struct Bench::Impl {
	std::map<Scenario, Setup> setups;

	Setup& setupFor(Scenario scenario) {
		auto [it, made] = setups.try_emplace(scenario);
		it->second.scenario = scenario;
		return it->second;
	}
	bool ensure(Setup& setup, int voices) {
		while (!setup.failed && setup.capacity < voices) {
			setup.failed = !addSynth(setup);
		}
		return !setup.failed;
	}
};

std::optional<Scenario> scenarioNamed(std::string_view name) {
	for (Scenario s : allScenarios()) {
		if (name == nameOf(s)) {
			return s;
		}
	}
	return std::nullopt;
}
char const* nameOf(Scenario scenario) {
	switch (scenario) {
	case Scenario::Raw:
		return "raw";
	case Scenario::Filtered:
		return "filtered";
	case Scenario::Fm:
		return "fm";
	}
	return "?";
}
std::vector<Scenario> allScenarios() {
	return {Scenario::Raw, Scenario::Filtered, Scenario::Fm};
}

Bench::Bench() : impl_(new Impl) {
	static bool booted = false;
	if (!booted) {
		host_main::boot();
		booted = true;
	}
	// The card is optional: no scenario reads it (the start-up song's task finds none and leaves a new song).
	if (std::getenv("HEADLESS_CARD") != nullptr) {
		StorageManager::initSD();
	}
	std::string whyNot;
	if (!host_audio::start("null", &whyNot)) {
		why_ = "the null codec didn't start: " + whyNot;
		return;
	}
	host_main::setAudioRoutineHooks(&beforeRoutine, &afterRoutine);
	// The start-up song's task (host_main::boot()) runs once the card is ready: let it, before the bench adds to the
	// song it leaves.
	host_main::run(1.0);
	if (currentSong == nullptr) {
		why_ = "no song after start-up";
	}
	recording.took.reserve(1 << 19);
	recording.rendered.reserve(1 << 19);
}

Bench::~Bench() {
	host_main::setAudioRoutineHooks(nullptr, nullptr);
	host_audio::stop();
	delete impl_;
}

Row Bench::run(StepOptions const& options) {
	Row row;
	row.options = options;
	int const n = options.voices;
	Setup& setup = impl_->setupFor(options.scenario);
	if (!impl_->ensure(setup, n)) {
		row.note = "couldn't set up the scenario";
		return row;
	}
	host_audio_null::setAlsaPosition(options.alsaPosition);
	host_audio_null::setBypassCullingOnEveryRender(options.limits == Limits::Lifted
	                                                || options.mode == Mode::Offline);

	// Nothing left from the step before: every voice gone.
	allOff(setup, setup.capacity);
	host_main::run(kSlice);
	AudioEngine::cpuDireness = 0;
	recording.timing = false;
	uint32_t const guardBefore = host_realtime::stats().timesGivenUp;

	// The warm-up: the note-ons a few at a time, then the engine runs to settleSeconds from the first. Whatever it
	// culled or didn't start by then is culledAtStart.
	double const warmUpStart = now();
	for (int voice = 0; voice < n; voice++) {
		noteOn(setup, voice);
		if ((voice + 1) % kNoteOnsAtATime == 0) {
			host_main::run(kStaggerSeconds);
		}
	}
	while (now() - warmUpStart < options.settleSeconds) {
		host_main::run(std::min(kSlice, std::max(0.001, options.settleSeconds - (now() - warmUpStart))));
	}
	row.started = heldVoices(setup);
	row.culledAtStart = n - row.started;
	row.heldMin = row.started;

	// The counts start afresh for the measuring: the engine's direness and headroom, the codec's.
	AudioEngine::cpuDireness = 0;
	recording.direnessMax = 0;
	recording.direnessFirst = -1;
	recording.noteOnAt = now();
	recording.took.clear();
	recording.rendered.clear();
	AudioEngine::resetRenderHeadroom();
	host_audio_null::resetHeadroom();
	uint64_t const codecBefore = host_audio::underruns();
	uint64_t const lateBefore = host_audio_null::latePeriods();
	host_audio::takeLevels();
	engine_late::Counts lateStart{};
	bool const lateStartRead = engine_late::read(lateStart);
	double const measureStart = now();
	double measured = 0;
	double busy = 0;

	if (options.mode == Mode::Realtime) {
		recording.timing = true;
		while (now() - measureStart < options.measureSeconds) {
			host_main::run(kSlice);
			row.heldMin = std::min(row.heldMin, heldVoices(setup));
		}
		recording.timing = false;
		measured = now() - measureStart;
		row.engineUnderruns = AudioEngine::renderHeadroom.underruns;
		row.engineNearMisses = AudioEngine::renderHeadroom.nearMisses;
		row.engineMinQueued = AudioEngine::renderHeadroom.minQueued;
		host_audio_null::Headroom const host = host_audio_null::headroom();
		row.hostFewestQueued = host.fewestQueued;
		row.hostNearMisses = host.nearMisses;
		row.codecUnderruns = host_audio::underruns() - codecBefore;
		row.latePeriods = host_audio_null::latePeriods() - lateBefore;
		engine_late::Counts lateEnd{};
		row.lateCountsRead = lateStartRead && engine_late::read(lateEnd);
		if (row.lateCountsRead) {
			row.cullsHard = lateEnd.culls.hard - lateStart.culls.hard;
			row.cullsSoft = lateEnd.culls.soft - lateStart.culls.soft;
			row.cullsUnderMin = lateEnd.culls.underMin - lateStart.culls.underMin;
			row.cullsSkipped = lateEnd.culls.skipped - lateStart.culls.skipped;
			row.direnessRises = lateEnd.direnessRises - lateStart.direnessRises;
		}
		row.peak = (double)host_audio::takeLevels().peak / 2147483647.0;
		row.budgetUs = 1e6 * SSI_TX_BUFFER_NUM_SAMPLES / kSampleRate;
	}
	else {
		// Offline: the engine's render alone, a fixed block at a time, paced to real time (as the voices' envelopes
		// and LFOs would run); no direness (held at 0), no culling, no scheduler.
		host_realtime::FirmwareThread const realtime;
		AudioEngine::audioRoutineLocked = true;
		AudioEngine::cpuDireness = 0;
		size_t const block = std::clamp<size_t>(options.block, 4, SSI_TX_BUFFER_NUM_SAMPLES);
		double const blockSeconds = (double)block / kSampleRate;
		size_t const blocks = (size_t)(options.measureSeconds / blockSeconds);
		for (size_t k = 0; k < blocks; k++) {
			double const due = measureStart + (double)k * blockSeconds;
			double wait = due - now();
			if (wait > 0) {
				timespec const t{.tv_sec = (time_t)wait, .tv_nsec = (long)((wait - std::floor(wait)) * 1e9)};
				clock_nanosleep(CLOCK_MONOTONIC, 0, &t, nullptr);
			}
			double const t0 = now();
			AudioEngine::renderAudio(block);
			double const took = now() - t0;
			AudioEngine::audioSampleTimer += block;
			AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd; // nothing to play
			if (recording.took.size() < recording.took.capacity()) {
				recording.took.push_back((float)took);
				recording.rendered.push_back((uint16_t)block);
			}
			if (k % (size_t)(kSlice / blockSeconds) == 0) {
				row.heldMin = std::min(row.heldMin, heldVoices(setup));
			}
		}
		AudioEngine::audioRoutineLocked = false;
		measured = now() - measureStart;
		row.budgetUs = 1e6 * blockSeconds;
	}

	// The figures.
	row.heldAtEnd = heldVoices(setup, &row.lpfOn, &row.hpfOn);
	row.heldMin = std::min(row.heldMin, row.heldAtEnd);
	row.culled = std::max(0, row.started - row.heldMin);
	row.direnessMax = recording.direnessMax;
	row.direnessFirst = recording.direnessFirst;
	row.guardGivenUp = host_realtime::stats().timesGivenUp - guardBefore;
	// Timing that can't be trusted: the firmware's thread lost its real-time priority, or the codec's pacer woke late.
	if (row.guardGivenUp > 0) {
		row.valid = false;
		row.note += "invalid: the spin guard made the firmware thread ordinary; ";
	}
	if (row.latePeriods > 0) {
		row.valid = false;
		row.note += "invalid: the codec's pacer woke late; ";
	}
	std::vector<double> us;
	std::vector<double> ratios;
	us.reserve(recording.took.size());
	for (size_t i = 0; i < recording.took.size(); i++) {
		double const t = recording.took[i];
		us.push_back(t * 1e6);
		busy += t;
		if (recording.rendered[i] > 0) {
			row.rendering++;
			ratios.push_back(t / ((double)recording.rendered[i] / kSampleRate));
		}
	}
	row.calls = us.size();
	if (!us.empty()) {
		row.meanUs = busy * 1e6 / (double)us.size();
		row.p99Us = percentile(us, 0.99);
		row.p999Us = percentile(us, 0.999);
		row.worstUs = *std::max_element(us.begin(), us.end());
	}
	if (!ratios.empty()) {
		row.p999Ratio = percentile(ratios, 0.999);
		row.worstRatio = *std::max_element(ratios.begin(), ratios.end());
	}
	row.loadPercent = measured > 0 ? 100 * busy / measured : 0;
	if (row.started < n) {
		row.note += std::to_string(row.started) + " of " + std::to_string(n) + " held after the warm-up";
	}

	allOff(setup, n);
	host_audio_null::setBypassCullingOnEveryRender(false);
	host_main::run(kSlice);
	return row;
}

std::string Bench::hostDescription() {
	std::ifstream cpuinfo("/proc/cpuinfo");
	std::string line, model, part;
	while (std::getline(cpuinfo, line)) {
		if (model.empty() && line.rfind("model name", 0) == 0) {
			model = line.substr(line.find(':') + 2);
		}
		if (part.empty() && line.rfind("CPU part", 0) == 0) {
			part = line.substr(line.find(':') + 2);
		}
	}
	if (model.empty()) {
		model = part == "0xd03" ? "Cortex-A53" : (part.empty() ? "unknown CPU" : "CPU part " + part);
	}
	return model + ", " + std::to_string(sysconf(_SC_NPROCESSORS_ONLN)) + " CPUs";
}

namespace {
std::string fmt(char const* format, auto... values) {
	char text[256];
	snprintf(text, sizeof text, format, values...);
	return text;
}
char const* modeName(StepOptions const& o) {
	return o.mode == Mode::Realtime ? "realtime" : "offline";
}
char const* limitsName(StepOptions const& o) {
	return o.limits == Limits::AsIs ? "as is" : "lifted";
}
} // namespace

std::string markdownHeader() {
	return "| Scenario | Limits | Phase | Block | N | Started (culled at start) | Culled measuring | Direness max "
	       "| Underruns host / engine | Near misses host / engine | Fewest queued host / engine "
	       "| Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |\n"
	       "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |";
}

std::string markdownRow(Row const& r) {
	auto const& o = r.options;
	std::string block = o.mode == Mode::Offline ? std::to_string(o.block) : "32 (ring 128)";
	bool const realtime = o.mode == Mode::Realtime;
	return fmt("| %s | %s | %s | %s | %d | %d (%d) | %d | %d ", nameOf(o.scenario), limitsName(o), r.phase.c_str(),
	           block.c_str(), o.voices, r.started, r.culledAtStart, r.culled, r.direnessMax)
	       + (realtime ? fmt("| %llu / %llu | %llu / %llu | %u / %u ", (unsigned long long)r.codecUnderruns,
	                         (unsigned long long)r.engineUnderruns, (unsigned long long)r.hostNearMisses,
	                         (unsigned long long)r.engineNearMisses, r.hostFewestQueued, r.engineMinQueued)
	                   : std::string("| - | - | - "))
	       + fmt("| %.0f / %.0f / %.0f | %.2f / %.2f | %.1f | %d / %d | %s | %s |", r.meanUs, r.p999Us, r.worstUs,
	             r.p999Ratio, r.worstRatio, r.loadPercent, r.lpfOn, r.hpfOn,
	             realtime ? (passed(r) ? "yes" : "no") : "-", r.note.c_str());
}

std::string csvHeader() {
	return "scenario,mode,block,limits,phase,voices,started,culled_at_start,held_min,held_end,culled,direness_max,"
	       "direness_first_s,codec_underruns,engine_underruns,host_near_misses,engine_near_misses,host_fewest_queued,"
	       "engine_min_queued,late_periods,calls,rendering_calls,mean_us,p99_us,p999_us,worst_us,p999_ratio,"
	       "worst_ratio,budget_us,load_pct,lpf_on,hpf_on,peak,guard_given_up,valid,passed,codec_position,culls_hard,"
	       "culls_soft,culls_under_min,culls_skipped,direness_rises,note";
}

std::string csvRow(Row const& r) {
	auto const& o = r.options;
	bool const realtime = o.mode == Mode::Realtime;
	std::string note = r.note;
	std::replace(note.begin(), note.end(), '"', '\'');
	return fmt("%s,%s,%zu,%s,%s,%d,%d,%d,%d,%d,%d,%d,%.3f,", nameOf(o.scenario), modeName(o),
	           realtime ? (size_t)host_audio_null::kPeriodFrames : o.block, o.limits == Limits::AsIs ? "asis" : "lifted",
	           r.phase.c_str(), o.voices, r.started, r.culledAtStart, r.heldMin, r.heldAtEnd, r.culled, r.direnessMax,
	           r.direnessFirst)
	       + fmt("%llu,%llu,%llu,%llu,%u,%u,%llu,%zu,%zu,", (unsigned long long)r.codecUnderruns,
	             (unsigned long long)r.engineUnderruns, (unsigned long long)r.hostNearMisses,
	             (unsigned long long)r.engineNearMisses, r.hostFewestQueued, r.engineMinQueued,
	             (unsigned long long)r.latePeriods, r.calls, r.rendering)
	       + fmt("%.1f,%.1f,%.1f,%.1f,%.3f,%.3f,%.1f,%.2f,", r.meanUs, r.p99Us, r.p999Us, r.worstUs, r.p999Ratio,
	             r.worstRatio, r.budgetUs, r.loadPercent)
	       + fmt("%d,%d,%.4f,%u,%d,%d,%s,", r.lpfOn, r.hpfOn, r.peak, r.guardGivenUp, r.valid ? 1 : 0,
	             realtime && passed(r) ? 1 : 0, o.alsaPosition ? "alsa" : "edge")
	       + (r.lateCountsRead ? fmt("%llu,%llu,%llu,%llu,%llu,", (unsigned long long)r.cullsHard,
	                                 (unsigned long long)r.cullsSoft, (unsigned long long)r.cullsUnderMin,
	                                 (unsigned long long)r.cullsSkipped, (unsigned long long)r.direnessRises)
	                           : std::string(",,,,,"))
	       + fmt("\"%s\"", note.c_str());
}

} // namespace voice_bench

namespace voice_bench {
Ramp::Ramp(RampOptions options) : options_(options), current_(options.from) {
	options_.resolution = std::max(1, options_.resolution);
	options_.step = std::max(1, options_.step);
	if (current_ < 1) {
		done_ = true;
	}
}
std::optional<Probe> Ramp::next() const {
	if (done_) {
		return std::nullopt;
	}
	return Probe{.voices = current_, .phase = phase_};
}
void Ramp::record(bool held) {
	if (done_) {
		return;
	}
	(held ? passes_ : fails_)++;
	// 2 of 3: two fails fail; two passes pass. In the coarse ramp and the halving a first pass is enough (a pass is a
	// pass; it's a failure that may be a fluke); a confirm needs two.
	bool const needsTwo = phase_ == Phase::Confirm || fails_ > 0;
	if (fails_ >= 2) {
		decided(false);
	}
	else if (passes_ >= (needsTwo ? 2 : 1)) {
		decided(true);
	}
}
void Ramp::stopCoarse() {
	if (done_ || phase_ != Phase::Coarse) {
		return;
	}
	passes_ = fails_ = 0;
	firstBad_ = 0;
	startConfirm();
}
void Ramp::startConfirm() {
	if (lastGood_ < 1 || options_.confirmRuns < 1) {
		done_ = true;
		confirmed_ = false;
		return;
	}
	phase_ = Phase::Confirm;
	current_ = lastGood_;
}
bool Ramp::startBisect() {
	if (!options_.bisect || firstBad_ - lastGood_ <= options_.resolution) {
		return false;
	}
	int const half = (firstBad_ - lastGood_) / 2;
	phase_ = Phase::Bisect;
	current_ = lastGood_ + std::max(options_.resolution, half / options_.resolution * options_.resolution);
	return true;
}
void Ramp::decided(bool held) {
	passes_ = fails_ = 0;
	switch (phase_) {
	case Phase::Coarse:
		if (held) {
			lastGood_ = current_;
			current_ += options_.step;
			if (options_.to > 0 && current_ > options_.to) {
				startConfirm();
			}
			return;
		}
		firstBad_ = current_;
		if (!startBisect()) {
			startConfirm();
		}
		return;
	case Phase::Bisect:
		(held ? lastGood_ : firstBad_) = current_;
		if (!startBisect()) {
			startConfirm();
		}
		return;
	case Phase::Confirm:
		if (held) {
			confirmed_ = true;
			done_ = true;
			return;
		}
		firstBad_ = current_;
		lastGood_ = current_ - options_.resolution;
		if (lastGood_ < 1) {
			lastGood_ = 0;
			done_ = true;
			return;
		}
		current_ = lastGood_;
		return;
	}
}
bool passed(Row const& row) {
	if (!row.valid || row.started < row.options.voices || row.codecUnderruns > 0) {
		return false;
	}
	return row.options.limits != Limits::AsIs || (row.culledAtStart == 0 && row.culled == 0);
}
char const* nameOf(Phase phase) {
	return phase == Phase::Coarse ? "coarse" : phase == Phase::Bisect ? "bisect" : "confirm";
}
double estimateRampSeconds(RampOptions const& ramp, RampTiming const& timing) {
	double const step = timing.settleSeconds + timing.stepSeconds + kStepOverheadSeconds;
	double coarse = 0;
	if (ramp.to > 0) {
		coarse = (double)((ramp.to - ramp.from) / std::max(1, ramp.step) + 1) * step;
	}
	if (timing.timeCapSeconds > 0) {
		double const capped = timing.timeCapSeconds + step; // the step running when the cap passes ends first
		coarse = ramp.to > 0 ? std::min(coarse, capped) : capped;
	}
	int halvings = 0;
	if (ramp.bisect) {
		for (int gap = ramp.step; gap > std::max(1, ramp.resolution); gap /= 2) {
			halvings++;
		}
	}
	double const confirm =
	    ramp.confirmRuns > 0 ? 2 * (timing.settleSeconds + timing.confirmSeconds + kStepOverheadSeconds) : 0;
	double const hold =
	    timing.holdSeconds > 0 ? timing.settleSeconds + timing.holdSeconds + kStepOverheadSeconds : 0;
	return kStartSeconds + coarse + halvings * step + confirm + hold;
}
double estimateOfflineSeconds(int points, int blocks, double settleSeconds, double stepSeconds) {
	return kStartSeconds + (double)(points * blocks) * (settleSeconds + stepSeconds + kStepOverheadSeconds);
}
CostFit fitCost(std::vector<std::pair<int, double>> const& points, double budgetUs) {
	CostFit fit;
	double const n = (double)points.size();
	if (points.size() < 2) {
		return fit;
	}
	double sx = 0, sy = 0, sxx = 0, sxy = 0;
	for (auto const& [voices, us] : points) {
		sx += voices;
		sy += us;
		sxx += (double)voices * voices;
		sxy += voices * us;
	}
	double const denominator = n * sxx - sx * sx;
	if (denominator == 0) {
		return fit;
	}
	fit.slopeUs = (n * sxy - sx * sy) / denominator;
	fit.interceptUs = (sy - fit.slopeUs * sx) / n;
	if (fit.slopeUs > 0 && budgetUs > fit.interceptUs) {
		fit.predictedMax = (int)std::floor((budgetUs - fit.interceptUs) / fit.slopeUs);
	}
	return fit;
}
} // namespace voice_bench
