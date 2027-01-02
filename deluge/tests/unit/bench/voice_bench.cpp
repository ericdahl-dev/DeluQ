// The voice benchmark (voice_bench.h): the scenarios built as the firmware builds a new synth, and the steps.
#include "voice_bench.h"
#include "engine_late.h"
#include "host_main.h"
#include "host_realtime.h"
#include "host_stop.h"
#include "null_card.h"

#include "definitions_cxx.hpp"
#include "dsp/dx/engine.h"
#include "memory/general_memory_allocator.h"
#include "model/clip/deferred_note_ons.h"
#include "model/clip/instrument_clip.h"
#include "model/model_stack.h"
#include "model/song/song.h"
#include "model/voice/voice.h"
#include "modulation/params/param.h"
#include "modulation/params/param_manager.h"
#include "modulation/params/param_set.h"
#include "processing/engines/audio_engine.h"
#include "processing/engines/voice_culling.h"
#include "processing/sound/sound_instrument.h"
#include "processing/stem_export/stem_export.h"
#include "storage/multi_range/multi_wave_table_range.h"
#include "storage/storage_manager.h"
#include "storage/wave_table/wave_table.h"
#include "storage/wave_table/wave_table_reader.h"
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
#include <optional>
#include <sched.h>
#include <sstream>
#include <unistd.h>
#include <utility>

extern Song* currentSong;

// audio_engine.cpp's own, which its header doesn't declare.
namespace AudioEngine {
void renderAudio(size_t numSamples);
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
extern volatile int voices_started_this_render;
extern float voiceStartTimeThisRender;
} // namespace AudioEngine

namespace {
// Limits lifted: the engine's culling off for every render. routine() clears AudioEngine::bypassCulling at its end and may
// render more than once, so it is set as each render begins: when the engine asks where the codec is in the ring
// (drivers/ssi/ssi.h), on its own thread. That call is wrapped at link time (CMakeLists.txt), so the Codec ring needn't
// know of it.
bool cullingLifted = false;
} // namespace
extern "C" {
void* __real_getTxBufferCurrentPlace();
void* __wrap_getTxBufferCurrentPlace() {
	if (cullingLifted) {
		AudioEngine::bypassCulling = true;
	}
	return __real_getTxBufferCurrentPlace();
}
}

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

// A filter's own scenario: raw with this filter, its cutoff and resonance as on their knobs (0 to 50).
struct OneFilter {
	Scenario scenario;
	char const* name;
	bool highPass;
	FilterMode mode;
	int32_t frequency;
	int32_t resonance;
};
constexpr std::array kOneFilter{
    OneFilter{Scenario::Lp12, "lp12", false, FilterMode::TRANSISTOR_12DB, 25, 5},
    OneFilter{Scenario::Lp24, "lp24", false, FilterMode::TRANSISTOR_24DB, 25, 5},
    OneFilter{Scenario::Lp24Resonant, "lp24-res", false, FilterMode::TRANSISTOR_24DB, 25, 40},
    OneFilter{Scenario::LpDrive, "lpdrive", false, FilterMode::TRANSISTOR_24DB_DRIVE, 25, 5},
    OneFilter{Scenario::LpDriveResonant, "lpdrive-res", false, FilterMode::TRANSISTOR_24DB_DRIVE, 42, 48},
    OneFilter{Scenario::Svf, "svf", false, FilterMode::SVF_BAND, 25, 20},
    OneFilter{Scenario::Hp, "hp", true, FilterMode::HPLADDER, 10, 10},
    OneFilter{Scenario::HpResonant, "hp-res", true, FilterMode::HPLADDER, 10, 45},
};
OneFilter const* oneFilterOf(Scenario scenario) {
	auto const* const at = std::ranges::find(kOneFilter, scenario, &OneFilter::scenario);
	return at == kOneFilter.end() ? nullptr : at;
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

// The wavetable scenario's table: 4 waves of 2048 samples (a Serum table's cycle), wave k (0 to 3) a sum of 8^k
// harmonics at 1/n, at most 200: from a sine to a bright saw. Built once by the firmware's own set-up (its bands, by
// FFT), which reads a file's first cluster from its card buffer: the bench has no card, so the table is put there.
// 16 KiB, half that buffer.
constexpr int kWaves = 4;
constexpr int kWaveSamples = 2048;
WaveTable* benchTable() {
	static WaveTable* table = nullptr;
	if (table != nullptr) {
		return table;
	}
	constexpr int32_t bytes = kWaves * kWaveSamples * (int32_t)sizeof(int16_t);
	if (smDeserializer.fileClusterBuffer == nullptr || Cluster::size < (size_t)bytes) {
		return nullptr;
	}
	std::vector<int16_t> samples;
	for (int wave = 0; wave < kWaves; wave++) {
		int const harmonics = std::min(200, 1 << (3 * wave));
		for (int i = 0; i < kWaveSamples; i++) {
			double sum = 0;
			for (int n = 1; n <= harmonics; n++) {
				sum += std::sin(2 * M_PI * n * i / kWaveSamples) / n;
			}
			samples.push_back((int16_t)std::lround(32767 * 0.4 * sum));
		}
	}
	auto* made = create<WaveTable>();
	if (made == nullptr) {
		return nullptr;
	}
	made->addReason(); // for good: the bench never lets go of it
	made->numChannels = 1;
	WaveTableReader reader;
	reader.currentClusterIndex = 0;
	reader.byteIndexWithinCluster = 0;
	reader.fileSize = bytes;
	reader.audioFile = made;
	std::memcpy(smDeserializer.fileClusterBuffer, samples.data(), bytes);
	if (made->setup(nullptr, kWaveSamples, 0, bytes, sizeof(int16_t), RawDataFormat::NATIVE, &reader) != Error::NONE) {
		return nullptr;
	}
	table = made;
	return table;
}

// A new synth and its clip, as a new song's first clip gets one (Song::ensureAtLeastOneSessionClip(), instruments.h).
bool addSynth(Setup& setup) {
	Song* song = currentSong;
	ParamManagerForTimeline synthParams;
	auto* synth = static_cast<SoundInstrument*>(StorageManager::createNewInstrument(OutputType::SYNTH, &synthParams));
	if (synth == nullptr) {
		return false;
	}
	bool const dx7 = setup.scenario == Scenario::Dx7Modern || setup.scenario == Scenario::Dx7Mki;
	synth->setupAsNewSynthType({.is_dx = dx7}, song, &synthParams);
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
	case Scenario::Lp12:
	case Scenario::Lp24:
	case Scenario::Lp24Resonant:
	case Scenario::LpDrive:
	case Scenario::LpDriveResonant:
	case Scenario::Svf:
	case Scenario::Hp:
	case Scenario::HpResonant: {
		OneFilter const& filter = *oneFilterOf(setup.scenario);
		synth->sources[0].oscType = OscType::SAW;
		synth->sources[1].oscType = OscType::SAW;
		synth->lpfMode = filter.highPass ? FilterMode::OFF : filter.mode;
		synth->hpfMode = filter.highPass ? filter.mode : FilterMode::OFF;
		int const frequency = filter.highPass ? params::LOCAL_HPF_FREQ : params::LOCAL_LPF_FREQ;
		int const resonance = filter.highPass ? params::LOCAL_HPF_RESONANCE : params::LOCAL_LPF_RESONANCE;
		setParam(p, frequency, getParamFromUserValue(frequency, filter.frequency));
		setParam(p, resonance, getParamFromUserValue(resonance, filter.resonance));
		break;
	}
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
	case Scenario::Dx7Modern:
	case Scenario::Dx7Mki: {
		// The firmware's new DX7 synth (oscillator 2 down, no velocity to volume), with the bench's patch. The engine is
		// set, not left on Auto, which changes to MkI by itself for some patches.
		synth->lpfMode = FilterMode::OFF;
		synth->hpfMode = FilterMode::OFF;
		DxPatch* const patch = synth->sources[0].ensureDxPatch();
		if (patch == nullptr) {
			return false;
		}
		auto const bytes = dx7Patch();
		std::copy(bytes.begin(), bytes.end(), patch->params);
		patch->setEngineMode(setup.scenario == Scenario::Dx7Modern ? 1 : 2);
		break;
	}
	case Scenario::Wavetable: {
		// Halfway through the table, so between its second and third waves: a voice reads both and crossfades.
		synth->lpfMode = FilterMode::OFF;
		synth->hpfMode = FilterMode::OFF;
		WaveTable* const table = benchTable();
		synth->sources[0].setOscType(OscType::WAVETABLE);
		MultiRange* const range = synth->sources[0].getOrCreateFirstRange();
		if (table == nullptr || range == nullptr) {
			return false;
		}
		range->getAudioFileHolder()->setAudioFile(table);
		setParam(p, params::LOCAL_OSC_A_WAVE_INDEX, 0);
		setParam(p, params::LOCAL_OSC_B_VOLUME, std::numeric_limits<int32_t>::min());
		break;
	}
	}
	synth->doneReadingFromFile();
	setup.synths.push_back(synth);
	setup.synthClips.push_back(clip);
	setup.capacity += kNotesPerSynth;
	return true;
}

// Whether a voice sounds from what its scenario is about (Row::onEngine).
bool isOnEngine(Scenario scenario, Sound& sound, Voice& voice) {
	Source& source = sound.sources[0];
	bool const subtractive = sound.synthMode == SynthMode::SUBTRACTIVE;
	switch (scenario) {
	case Scenario::Lp12:
	case Scenario::Lp24:
	case Scenario::Lp24Resonant:
	case Scenario::LpDrive:
	case Scenario::LpDriveResonant:
	case Scenario::Svf:
	case Scenario::Hp:
	case Scenario::HpResonant:
	case Scenario::Raw:
	case Scenario::Filtered:
		return subtractive && source.oscType == OscType::SAW && sound.sources[1].oscType == OscType::SAW;
	case Scenario::Fm:
		return sound.synthMode == SynthMode::FM;
	case Scenario::Dx7Modern:
	case Scenario::Dx7Mki: {
		if (!subtractive || source.oscType != OscType::DX7 || source.dxPatch == nullptr
		    || voice.unisonParts[0].sources[0].dxVoice == nullptr) {
			return false;
		}
		// patch->core is what DxVoice::compute() renders with; Modern's own `neon` picks its kernel.
		return scenario == Scenario::Dx7Mki
		           ? source.dxPatch->core == &dxEngine->engineMkI
		           : source.dxPatch->core == &dxEngine->engineModern && dxEngine->engineModern.neon;
	}
	case Scenario::Wavetable:
		return subtractive && source.oscType == OscType::WAVETABLE && voice.guides[0].audioFileHolder != nullptr
		       && voice.guides[0].audioFileHolder->audioFile == benchTable();
	}
	return false;
}

int heldVoices(Setup const& setup, int* lpf = nullptr, int* hpf = nullptr, int* onEngine = nullptr) {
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
				if (onEngine != nullptr && isOnEngine(setup.scenario, *sound, *voice)) {
					(*onEngine)++;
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
	for (Scenario s : filterScenarios()) {
		if (name == nameOf(s)) {
			return s;
		}
	}
	return std::nullopt;
}
char const* nameOf(Scenario scenario) {
	if (OneFilter const* const filter = oneFilterOf(scenario)) {
		return filter->name;
	}
	switch (scenario) {
	case Scenario::Raw:
		return "raw";
	case Scenario::Filtered:
		return "filtered";
	case Scenario::Fm:
		return "fm";
	case Scenario::Dx7Modern:
		return "dx7-modern";
	case Scenario::Dx7Mki:
		return "dx7-mki";
	case Scenario::Wavetable:
		return "wavetable";
	default:
		break;
	}
	return "?";
}
std::vector<Scenario> allScenarios() {
	return {Scenario::Raw,       Scenario::Filtered, Scenario::Fm,
	        Scenario::Dx7Modern, Scenario::Dx7Mki,   Scenario::Wavetable};
}
std::vector<Scenario> filterScenarios() {
	std::vector<Scenario> scenarios{Scenario::Raw};
	for (OneFilter const& filter : kOneFilter) {
		scenarios.push_back(filter.scenario);
	}
	return scenarios;
}

std::array<uint8_t, 156> dx7Patch() {
	std::array<uint8_t, 156> patch{};
	// Operators 1 to 6: 1, 3 and 5 are the carriers, at the note's pitch, its octave and its twelfth; 2, 4 and 6 each
	// modulate the one before, at 1, 2 and 3 times the note.
	constexpr std::array<uint8_t, 6> kLevel = {90, 78, 90, 78, 90, 78};
	constexpr std::array<uint8_t, 6> kCoarse = {1, 1, 2, 2, 3, 3};
	for (int op = 1; op <= 6; op++) {
		uint8_t* const o = &patch[(6 - op) * 21]; // the sixth comes first
		std::fill_n(o, 7, 99);                    // rates, and levels 1 to 3; level 4 is 0: it ends with the note
		o[16] = kLevel[op - 1];
		o[18] = kCoarse[op - 1];
		o[20] = 7; // no detune
	}
	std::fill_n(&patch[126], 4, 99); // the pitch envelope's rates
	std::fill_n(&patch[130], 4, 50); // and levels: no bend
	patch[134] = 4;                  // algorithm 5: 2 on 1, 4 on 3, 6 on 5
	patch[135] = 6;                  // feedback, on operator 6
	patch[136] = 1;                  // the operators' phases start together
	patch[144] = 24;                 // no transpose
	patch[155] = 0x3F;               // every operator switched on
	return patch;
}

Bench::Bench(host_audio::NullCard& card) : card_(card), impl_(new Impl) {
	static bool booted = false;
	if (!booted) {
		host_main::boot();
		booted = true;
	}
	// The card is optional: no scenario reads it (the start-up song's task finds none and leaves a new song).
	if (std::getenv("HEADLESS_CARD") != nullptr) {
		StorageManager::initSD();
	}
	if (!host_audio::startOn(card_)) {
		why_ = "the Codec ring plays to another card already";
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
	cullingLifted = options.limits == Limits::Lifted || options.mode == Mode::Offline;

	// Nothing left from the step before: every voice gone.
	allOff(setup, setup.capacity);
	host_main::run(kSlice);
	AudioEngine::cpuDireness = 0;
	recording.timing = false;

	// Real-time from here to the end of the measuring, as deluq's thread is for as long as it plays. host_main::run() alone
	// makes it so for the length of a run only, and between two runs, ten times a second, it was an ordinary thread for a
	// moment: any other on its CPU could then take it for a tick or so, with the ring draining (docs/benchmarks/voices.md).
	std::optional<host_realtime::FirmwareThread> realtime(std::in_place);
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
	while (now() - warmUpStart < options.settleSeconds && !host_stop::requested()) {
		host_main::run(std::min(kSlice, std::max(0.001, options.settleSeconds - (now() - warmUpStart))));
	}
	row.started = heldVoices(setup);
	row.culledAtStart = n - row.started;
	row.heldMin = row.started;

	// The counts start afresh for the measuring: the engine's direness and headroom, the ring's.
	AudioEngine::cpuDireness = 0;
	recording.direnessMax = 0;
	recording.direnessFirst = -1;
	recording.noteOnAt = now();
	recording.took.clear();
	recording.rendered.clear();
	AudioEngine::resetRenderHeadroom();
	uint64_t const lateWakeUpsBefore = card_.lateWakeUps();
	host_audio::takeLevels();
	engine_late::Counts lateStart{};
	bool const lateStartRead = engine_late::read(lateStart);
	double const measureStart = now();
	double measured = 0;
	double busy = 0;

	if (options.mode == Mode::Realtime) {
		recording.timing = true;
		while (now() - measureStart < options.measureSeconds && !host_stop::requested()) {
			host_main::run(kSlice);
			if (host_realtime::stats().realtime && (sched_getscheduler(0) & ~SCHED_RESET_ON_FORK) != SCHED_FIFO) {
				row.ordinarySlices++;
			}
			row.heldMin = std::min(row.heldMin, heldVoices(setup));
		}
		recording.timing = false;
		measured = now() - measureStart;
		row.engineUnderruns = AudioEngine::renderHeadroom.underruns;
		row.engineNearMisses = AudioEngine::renderHeadroom.nearMisses;
		row.engineMinQueued = AudioEngine::renderHeadroom.minQueued;
		row.lateWakeUps = card_.lateWakeUps() - lateWakeUpsBefore;
		engine_late::Counts lateEnd{};
		row.lateCountsRead = lateStartRead && engine_late::read(lateEnd);
		if (row.lateCountsRead) {
			row.latePeriods = lateEnd.latePeriods - lateStart.latePeriods;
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
		AudioEngine::audioRoutineLocked = true;
		AudioEngine::cpuDireness = 0;
		size_t const block = std::clamp<size_t>(options.block, 1, SSI_TX_BUFFER_NUM_SAMPLES);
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
	row.guardGivenUp = host_realtime::stats().timesGivenUp - guardBefore;
	realtime.reset(); // sorting half a million times would trip the spin guard
	row.heldAtEnd = heldVoices(setup, &row.lpfOn, &row.hpfOn, &row.onEngine);
	row.heldMin = std::min(row.heldMin, row.heldAtEnd);
	row.culled = std::max(0, row.started - row.heldMin);
	row.direnessMax = recording.direnessMax;
	row.direnessFirst = recording.direnessFirst;
	// Timing that can't be trusted: the firmware's thread lost its real-time priority, or the null card woke late.
	if (row.guardGivenUp > 0) {
		row.valid = false;
		row.note += "invalid: the spin guard made the firmware thread ordinary; ";
	}
	if (row.ordinarySlices > 0) {
		row.valid = false;
		row.note += "invalid: the firmware thread was ordinary between " + std::to_string(row.ordinarySlices)
		            + " slices; ";
	}
	if (row.onEngine < row.heldAtEnd) {
		row.valid = false;
		row.note += "invalid: only " + std::to_string(row.onEngine) + " of " + std::to_string(row.heldAtEnd)
		            + " held voices on the scenario's engine; ";
	}
	if (row.lateWakeUps > 0) {
		row.valid = false;
		row.note += "invalid: the null card woke late; ";
	}
	if (options.mode == Mode::Realtime && !row.lateCountsRead) {
		row.valid = false;
		row.note += "invalid: the late periods couldn't be read; ";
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
	cullingLifted = false;
	host_main::run(kSlice);
	return row;
}

Bench::NoteOnCost Bench::noteOnCost(Scenario scenario, int voices, size_t block, bool soundsAtOnce, int chords) {
	constexpr size_t kSteady = 32; // renders after the timed ones, for what the chord costs held
	NoteOnCost cost;
	block = std::clamp<size_t>(block, 4, SSI_TX_BUFFER_NUM_SAMPLES);
	cost.budgetUs = 1e6 * (double)block / kSampleRate;
	cost.held = voices;
	cost.started.fill(voices);
	Setup& setup = impl_->setupFor(scenario);
	if (!impl_->ensure(setup, voices)) {
		cost.note = "couldn't set up the scenario";
		return cost;
	}
	cullingLifted = true;
	allOff(setup, setup.capacity);
	host_main::run(kSlice);
	bool const was = std::exchange(Voice::soundsAtOnce, soundsAtOnce);
	// As in the firmware's offline export: up to its limit of voice starts a render, whatever its estimate of the time
	// left says (there is no codec to be in time for here). So it is the most a render may have to start.
	bool const exporting = std::exchange(stemExport.processStarted, true);
	bool const offline = std::exchange(stemExport.renderOffline, true);
	std::array<std::vector<double>, NoteOnCost::kRenders> took;
	std::vector<double> steady;
	{
		host_realtime::FirmwareThread const realtime;
		AudioEngine::audioRoutineLocked = true;
		auto const render = [&](bool noteOns) {
			double const t0 = now();
			// The per-render voice-start limit, which routine_() resets.
			AudioEngine::voices_started_this_render = 0;
			AudioEngine::voiceStartTimeThisRender = 0;
			AudioEngine::cpuDireness = 0;
			if (noteOns) {
				for (int voice = 0; voice < voices; voice++) {
					noteOn(setup, voice);
				}
			}
			DeferredNoteOns::sendWhatCanStart();
			AudioEngine::renderAudio(block);
			double const us = (now() - t0) * 1e6;
			AudioEngine::audioSampleTimer += block;
			AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd; // nothing to play
			return us;
		};
		for (int chord = 0; chord < chords; chord++) {
			for (int k = 0; k < 4; k++) {
				render(false);
			}
			for (size_t k = 0; k < NoteOnCost::kRenders; k++) {
				took[k].push_back(render(k == 0));
				cost.started[k] = std::min(cost.started[k], heldVoices(setup));
			}
			for (size_t k = 0; k < kSteady; k++) {
				steady.push_back(render(false));
			}
			cost.held = std::min(cost.held, heldVoices(setup));
			allOff(setup, voices);
			timespec const rest{.tv_sec = 0, .tv_nsec = 2'000'000}; // the other threads' turn: this one is real-time
			clock_nanosleep(CLOCK_MONOTONIC, 0, &rest, nullptr);
		}
		AudioEngine::audioRoutineLocked = false;
	}
	Voice::soundsAtOnce = was;
	stemExport.processStarted = exporting;
	stemExport.renderOffline = offline;
	cullingLifted = false;
	for (size_t k = 0; k < NoteOnCost::kRenders; k++) {
		cost.medianUs[k] = percentile(took[k], 0.5);
		cost.p99Us[k] = percentile(took[k], 0.99);
	}
	cost.steadyUs = percentile(steady, 0.5);
	host_main::run(kSlice);
	return cost;
}

std::vector<FilterSwitch> filterSwitches() {
	using enum FilterMode;
	std::vector<FilterSwitch> switches;
	// A little resonance, where the plain ladders run four samples at once, and a lot, where they saturate
	for (int32_t const resonance : {5, 40}) {
		switches.push_back({"lp12 to lp24", TRANSISTOR_12DB, OFF, TRANSISTOR_24DB, OFF, resonance});
		switches.push_back({"lp24 to lpdrive", TRANSISTOR_24DB, OFF, TRANSISTOR_24DB_DRIVE, OFF, resonance});
		switches.push_back({"lpdrive to svf", TRANSISTOR_24DB_DRIVE, OFF, SVF_BAND, OFF, resonance});
		switches.push_back({"svf to lp24", SVF_BAND, OFF, TRANSISTOR_24DB, OFF, resonance});
		switches.push_back({"off to lp24", OFF, OFF, TRANSISTOR_24DB, OFF, resonance});
		switches.push_back({"off to lp24 and hp", OFF, OFF, TRANSISTOR_24DB, HPLADDER, resonance});
	}
	return switches;
}

Bench::SwitchCost Bench::switchCost(FilterSwitch const& change, int voices, size_t block, int times) {
	constexpr size_t kFadeFrames = 1024; // a filter fades in over some 700
	SwitchCost cost;
	block = std::clamp<size_t>(block, 1, SSI_TX_BUFFER_NUM_SAMPLES);
	cost.budgetUs = 1e6 * (double)block / kSampleRate;
	cost.running = voices;
	// Raw's own synths, and their settings put back after
	Setup& setup = impl_->setupFor(Scenario::Raw);
	if (!impl_->ensure(setup, voices)) {
		cost.note = "couldn't set up the scenario";
		return cost;
	}
	cullingLifted = true;
	allOff(setup, setup.capacity);
	host_main::run(kSlice);
	auto const setModes = [&](FilterMode lpf, FilterMode hpf) {
		for (SoundInstrument* const synth : setup.synths) {
			synth->lpfMode = lpf;
			synth->hpfMode = hpf;
		}
	};
	std::vector<std::array<int32_t, 4>> were;
	constexpr std::array<int, 4> kParams{params::LOCAL_LPF_FREQ, params::LOCAL_LPF_RESONANCE, params::LOCAL_HPF_FREQ,
	                                     params::LOCAL_HPF_RESONANCE};
	std::array<int32_t, 4> const knobs{25, change.resonance, 10, change.resonance};
	for (InstrumentClip* const clip : setup.synthClips) {
		auto& were4 = were.emplace_back();
		for (size_t i = 0; i < kParams.size(); i++) {
			were4[i] = clip->paramManager.getPatchedParamSet()->params[kParams[i]].getCurrentValue();
			setParam(clip->paramManager, kParams[i], getParamFromUserValue(kParams[i], knobs[i]));
		}
	}
	setModes(change.lpfFrom, change.hpfFrom);
	for (int voice = 0; voice < voices; voice++) { // the notes start with the params as they now are
		noteOn(setup, voice);
		if ((voice + 1) % kNoteOnsAtATime == 0) {
			host_main::run(kStaggerSeconds);
		}
	}
	host_main::run(kSlice);
	std::vector<double> first, second, steady;
	{
		host_realtime::FirmwareThread const realtime;
		AudioEngine::audioRoutineLocked = true;
		auto const render = [&] {
			AudioEngine::cpuDireness = 0;
			double const t0 = now();
			AudioEngine::renderAudio(block);
			double const us = (now() - t0) * 1e6;
			AudioEngine::audioSampleTimer += block;
			AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd; // nothing to play
			return us;
		};
		for (int k = 0; k < times && !host_stop::requested(); k++) {
			setModes(change.lpfFrom, change.hpfFrom);
			for (int before = 0; before < 4; before++) {
				render();
			}
			setModes(change.lpfTo, change.hpfTo);
			first.push_back(render());
			int lpf = 0, hpf = 0;
			heldVoices(setup, &lpf, &hpf);
			cost.running = std::min({cost.running, change.lpfTo == FilterMode::OFF ? voices : lpf,
			                         change.hpfTo == FilterMode::OFF ? voices : hpf});
			second.push_back(render());
			for (size_t frames = 2 * block; frames < kFadeFrames; frames += block) {
				render();
			}
			for (int held = 0; held < 4; held++) {
				steady.push_back(render());
			}
			timespec const rest{.tv_sec = 0, .tv_nsec = 2'000'000}; // the other threads' turn: this one is real-time
			clock_nanosleep(CLOCK_MONOTONIC, 0, &rest, nullptr);
		}
		AudioEngine::audioRoutineLocked = false;
	}
	allOff(setup, setup.capacity);
	setModes(FilterMode::OFF, FilterMode::OFF);
	for (size_t clip = 0; clip < setup.synthClips.size(); clip++) {
		for (size_t i = 0; i < kParams.size(); i++) {
			setParam(setup.synthClips[clip]->paramManager, kParams[i], were[clip][i]);
		}
	}
	cullingLifted = false;
	if (!first.empty()) {
		cost.firstUs = percentile(first, 0.5);
		cost.firstP99Us = percentile(first, 0.99);
		cost.firstWorstUs = *std::max_element(first.begin(), first.end());
		cost.secondUs = percentile(second, 0.5);
		cost.steadyUs = percentile(steady, 0.5);
	}
	host_main::run(kSlice);
	return cost;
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
	       "| Late periods | Engine underruns / near misses | Fewest queued "
	       "| Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |\n"
	       "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |";
}

std::string markdownRow(Row const& r) {
	auto const& o = r.options;
	std::string block = o.mode == Mode::Offline ? std::to_string(o.block) : "32 (ring 128)";
	bool const realtime = o.mode == Mode::Realtime;
	return fmt("| %s | %s | %s | %s | %d | %d (%d) | %d | %d ", nameOf(o.scenario), limitsName(o), r.phase.c_str(),
	           block.c_str(), o.voices, r.started, r.culledAtStart, r.culled, r.direnessMax)
	       + (realtime ? fmt("| %llu | %llu / %llu | %u ", (unsigned long long)r.latePeriods,
	                         (unsigned long long)r.engineUnderruns, (unsigned long long)r.engineNearMisses,
	                         r.engineMinQueued)
	                   : std::string("| - | - | - "))
	       + fmt("| %.0f / %.0f / %.0f | %.2f / %.2f | %.1f | %d / %d | %s | %s |", r.meanUs, r.p999Us, r.worstUs,
	             r.p999Ratio, r.worstRatio, r.loadPercent, r.lpfOn, r.hpfOn,
	             realtime ? (passed(r) ? "yes" : "no") : "-", r.note.c_str());
}

// The columns are as they were before the bench ran on the Codec ring, so bench-summary.py reads old and new results alike:
// codec_underruns is the late periods, late_periods the null card's late wake-ups, the null codec's own headroom
// (host_near_misses, host_fewest_queued) is empty, and codec_position says "ring", where the old codec's rows say "alsa"
// or "edge".
std::string csvHeader() {
	return "scenario,mode,block,limits,phase,voices,started,culled_at_start,held_min,held_end,culled,direness_max,"
	       "direness_first_s,codec_underruns,engine_underruns,host_near_misses,engine_near_misses,host_fewest_queued,"
	       "engine_min_queued,late_periods,calls,rendering_calls,mean_us,p99_us,p999_us,worst_us,p999_ratio,"
	       "worst_ratio,budget_us,load_pct,lpf_on,hpf_on,peak,guard_given_up,valid,passed,codec_position,culls_hard,"
	       "culls_soft,culls_under_min,culls_skipped,direness_rises,on_engine,note";
}

std::string csvRow(Row const& r) {
	auto const& o = r.options;
	bool const realtime = o.mode == Mode::Realtime;
	std::string note = r.note;
	std::replace(note.begin(), note.end(), '"', '\'');
	return fmt("%s,%s,%zu,%s,%s,%d,%d,%d,%d,%d,%d,%d,%.3f,", nameOf(o.scenario), modeName(o),
	           realtime ? (size_t)host_audio::Period::kFrames : o.block, o.limits == Limits::AsIs ? "asis" : "lifted",
	           r.phase.c_str(), o.voices, r.started, r.culledAtStart, r.heldMin, r.heldAtEnd, r.culled, r.direnessMax,
	           r.direnessFirst)
	       + fmt("%llu,%llu,,%llu,,%u,%llu,%zu,%zu,", (unsigned long long)r.latePeriods,
	             (unsigned long long)r.engineUnderruns, (unsigned long long)r.engineNearMisses, r.engineMinQueued,
	             (unsigned long long)r.lateWakeUps, r.calls, r.rendering)
	       + fmt("%.1f,%.1f,%.1f,%.1f,%.3f,%.3f,%.1f,%.2f,", r.meanUs, r.p99Us, r.p999Us, r.worstUs, r.p999Ratio,
	             r.worstRatio, r.budgetUs, r.loadPercent)
	       + fmt("%d,%d,%.4f,%u,%d,%d,ring,", r.lpfOn, r.hpfOn, r.peak, r.guardGivenUp, r.valid ? 1 : 0,
	             realtime && passed(r) ? 1 : 0)
	       + (r.lateCountsRead ? fmt("%llu,%llu,%llu,%llu,%llu,", (unsigned long long)r.cullsHard,
	                                 (unsigned long long)r.cullsSoft, (unsigned long long)r.cullsUnderMin,
	                                 (unsigned long long)r.cullsSkipped, (unsigned long long)r.direnessRises)
	                           : std::string(",,,,,"))
	       + fmt("%d,\"%s\"", r.onEngine, note.c_str());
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
	if (done_ || phase_ != Phase::Coarse || fails_ > 0) {
		return;
	}
	passes_ = 0;
	capped_ = true;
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
		confirmDrop_ = confirmDrop_ > 0 ? 2 * confirmDrop_ : options_.resolution;
		lastGood_ = current_ - confirmDrop_;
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
	if (!row.valid || row.started < row.options.voices || row.latePeriods > 0) {
		return false;
	}
	return row.options.limits != Limits::AsIs || (row.culledAtStart == 0 && row.culled == 0);
}
std::string Ramp::ending() const {
	std::string const held = (lastGood_ > 0 ? std::to_string(lastGood_) : std::string("nothing")) + " held";
	if (!done_) {
		return "not finished: " + held + " so far";
	}
	if (firstBad_ > 0) {
		return "a limit: " + held + ", " + std::to_string(firstBad_) + " failed";
	}
	return "only a floor: " + held + " and nothing failed "
	       + (capped_ ? "before the time cap" : "up to the ramp's top");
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
