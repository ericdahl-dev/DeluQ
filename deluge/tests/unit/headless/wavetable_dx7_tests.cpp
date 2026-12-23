// Wavetable and DX7 synths, as a player meets them (Dex 3nhdia8u): a synth preset on the card is loaded by the
// firmware, a note is played, and what the song renders is checked for its pitch and its harmonics, not only for being
// louder than silence. Loading a wavetable runs NE10's FFTs (storage/wave_table), and a DX7 note its operators' kernel
// (dsp/dx/fm_op_kernel.cpp): the engine's own NEON on ARM, the engine's C elsewhere (../firmware/host_dsp_c.cpp).
// Those two alone, against known answers, are in dsp_known_answers_tests.cpp.
//
// The wavetable, the samples and the DX7 patches are made here: nothing of the Deluge's factory card is used.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "instruments.h"
#include "model/sample/sample.h"
#include "processing/engines/audio_engine.h"
#include "spectrum.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/multi_range/multisample_range.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

extern "C" {
#include "ff.h"
}

namespace AudioEngine {
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
// audio_engine.cpp's own, which its header doesn't declare: the voices started this render, which routine_() resets.
extern volatile int voices_started_this_render;
extern float voiceStartTimeThisRender;
} // namespace AudioEngine

namespace {
constexpr double kRate = 44100;
constexpr char const* kFolder = "SAMPLES/DELUQTST";

double frequencyOf(int note) {
	return 440 * std::pow(2.0, (note - 69) / 12.0);
}

void writeToCard(std::string const& path, void const* bytes, size_t size) {
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, path.c_str(), FA_WRITE | FA_CREATE_ALWAYS));
	UINT written = 0;
	CHECK_EQUAL(FR_OK, f_write(&file, bytes, size, &written));
	CHECK_EQUAL(size, written);
	CHECK_EQUAL(FR_OK, f_close(&file));
}
void makeFolder(char const* path) {
	FRESULT const made = f_mkdir(path);
	CHECK(made == FR_OK || made == FR_EXIST);
}
void mountTheCard() {
	bootOnce();
	CHECK(StorageManager::initSD() == Error::NONE);
	makeFolder("SAMPLES");
	makeFolder(kFolder);
}

/// A 16-bit mono WAV at 44.1 kHz of `frames` samples, each -1 to 1. A path is given one content only: the firmware
/// keeps the files it has read.
void writeWav(std::string const& path, uint32_t frames, std::function<double(uint32_t)> const& at) {
	std::vector<uint8_t> wav;
	auto const put = [&wav](uint32_t value, int bytes) {
		for (int i = 0; i < bytes; i++) {
			wav.push_back((value >> (8 * i)) & 0xFF);
		}
	};
	auto const tag = [&wav](char const* four) { wav.insert(wav.end(), four, four + 4); };
	tag("RIFF"), put(36 + frames * 2, 4), tag("WAVE");
	tag("fmt "), put(16, 4), put(1, 2), put(1, 2), put(44100, 4), put(88200, 4), put(2, 2), put(16, 2);
	tag("data"), put(frames * 2, 4);
	for (uint32_t i = 0; i < frames; i++) {
		put(static_cast<uint16_t>(static_cast<int16_t>(std::lround(32767 * at(i)))), 2);
	}
	writeToCard(path, wav.data(), wav.size());
}

/// A synth preset, as the firmware writes one (Sound::writeToFile()), with the given osc1, and nothing else heard: osc2
/// down, filters open, a full sustain.
std::string presetXml(std::string const& osc1Attributes, char const* wavePosition) {
	return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound firmwareVersion=\"c1.4.0\" "
	       "earliestCompatibleFirmware=\"4.1.0-alpha\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" "
	       "lpfMode=\"24dB\" modFXType=\"none\" maxVoices=\"8\">\n<osc1 "
	       + osc1Attributes
	       + " />\n<osc2 type=\"sine\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\" />\n"
	         "<unison num=\"1\" detune=\"8\" />\n"
	         "<defaultParams portamento=\"0x80000000\" oscAVolume=\"0x7FFFFFFF\" oscAPulseWidth=\"0x00000000\" "
	         "oscAWavetablePosition=\""
	       + wavePosition
	       + "\" oscBVolume=\"0x80000000\" noiseVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" pan=\"0x00000000\" "
	         "lpfFrequency=\"0x7FFFFFFF\" lpfResonance=\"0x80000000\" hpfFrequency=\"0x80000000\" "
	         "hpfResonance=\"0x80000000\" modFXDepth=\"0x80000000\" delayFeedback=\"0x80000000\" "
	         "reverbAmount=\"0x80000000\" sampleRateReduction=\"0x80000000\" bitCrush=\"0x80000000\" "
	         "waveFold=\"0x80000000\">\n"
	         "<envelope1 attack=\"0x80000000\" decay=\"0xE6666654\" sustain=\"0x7FFFFFFF\" release=\"0x80000000\" />\n"
	         "</defaultParams>\n</sound>\n";
}

/// The booted song set aside while a test's own song plays a preset loaded from the card, and put back after.
class PresetFromTheCard {
public:
	/// Writes the preset to the card and loads it, as the preset browser does, into a new track. Not to SYNTHS: a
	/// later start-up on this card would load it from there into its first track.
	explicit PresetFromTheCard(std::string const& name, std::string const& xml)
	    : booted_((bootOnce(), currentSong)), world_(std::make_unique<Instruments>()) {
		AudioEngine::audioRoutineLocked = false;
		std::string const path = std::string(kFolder) + "/" + name + ".XML";
		writeToCard(path, xml.data(), xml.size());
		FilePointer pointer{};
		CHECK(StorageManager::fileExists(path.c_str(), &pointer));
		String presetName;
		String folder;
		CHECK(presetName.set(name.c_str()) == Error::NONE);
		CHECK(folder.set(kFolder) == Error::NONE);
		Instrument* loaded = nullptr;
		CHECK(StorageManager::loadInstrumentFromFile(currentSong, nullptr, OutputType::SYNTH, false, &loaded, &pointer,
		                                             &presetName, &folder)
		      == Error::NONE);
		loaded->loadAllAudioFiles(true);
		synth = static_cast<SoundInstrument*>(loaded);
		clip_ = create<InstrumentClip>(currentSong);
		clip_->loopLength = 96;
		CHECK(currentSong->sessionClips.insertClipAtIndex(clip_, 0) == Error::NONE);
		CHECK(clip_->setAudioInstrument(synth, currentSong, true, nullptr) == Error::NONE);
		currentSong->addOutput(synth);
		synth->setActiveClip(setupModelStackWithSong(memory_.data(), currentSong)->addTimelineCounter(clip_),
		                     PgmChangeSend::NEVER);
		stack_ = setupModelStackWithSong(memory_.data(), currentSong)
		             ->addTimelineCounter(clip_)
		             ->addOtherTwoThingsButNoNoteRow(synth, &clip_->paramManager);
		AudioEngine::audioRoutineLocked = true;
	}
	~PresetFromTheCard() {
		synth->killAllVoices();
		world_.reset();
		currentSong = booted_;
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd;
		AudioEngine::audioRoutineLocked = false;
	}
	PresetFromTheCard(PresetFromTheCard const&) = delete;
	PresetFromTheCard& operator=(PresetFromTheCard const&) = delete;

	/// A note held for a moment, then this many frames of it, from the mix's left channel.
	std::vector<double> play(int note, size_t frames = 16384) {
		synth->sendNote(stack_, true, note, mpe_.data(), 0, 100, 0, 0, 0);
		std::vector<double> heard;
		for (size_t skip = 0; skip < 4096; skip += mix_.size()) {
			render();
		}
		while (heard.size() < frames) {
			render();
			for (auto const& frame : mix_) {
				heard.push_back(frame.l);
			}
		}
		synth->sendNote(stack_, false, note, mpe_.data(), 0, 64, 0, 0, 0);
		released_ = true;
		return heard;
	}
	/// The loudest sample a while after the note's release.
	double tail() {
		CHECK(released_);
		for (int block = 0; block < 700; block++) { // 2 s
			render();
		}
		double peak = 0;
		for (int block = 0; block < 20; block++) {
			render();
			for (auto const& frame : mix_) {
				peak = std::max(peak, std::abs(static_cast<double>(frame.l)));
			}
		}
		return peak;
	}

	SoundInstrument* synth = nullptr;

private:
	void render() {
		mix_.fill({});
		reverb_.fill(0);
		// As the audio routine does before each render, or no voice starts past the firmware's limit.
		AudioEngine::voices_started_this_render = 0;
		AudioEngine::voiceStartTimeThisRender = 0;
		currentSong->renderAudio(mix_, reverb_.data(), 0);
	}

	Song* booted_;
	std::unique_ptr<Instruments> world_;
	InstrumentClip* clip_ = nullptr;
	ModelStackWithThreeMainThings* stack_ = nullptr;
	bool released_ = false;
	std::array<int16_t, kNumExpressionDimensions> mpe_{};
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory_{};
	alignas(CACHE_LINE_SIZE) std::array<StereoSample, 128> mix_{};
	alignas(CACHE_LINE_SIZE) std::array<int32_t, 256> reverb_{};
};

bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}

/// A 2-cycle table, 2048 samples a cycle (the size a Serum table has): the first a sine, the second a sum of its
/// first 200 harmonics at 1/n, a saw. Between them its bands need every harmonic the FFTs keep.
constexpr uint32_t kCycle = 2048;
constexpr int kSawHarmonics = 200;
double tableSample(uint32_t i) {
	double const phase = 2 * M_PI * (i % kCycle) / kCycle;
	if (i < kCycle) {
		return 0.5 * std::sin(phase);
	}
	double sum = 0;
	for (int n = 1; n <= kSawHarmonics; n++) {
		sum += std::sin(n * phase) / n;
	}
	return 0.4 * sum;
}
std::string wavetablePreset(char const* wavePosition) {
	std::string const path = std::string(kFolder) + "/TABLE.WAV";
	mountTheCard();
	writeWav(path, 2 * kCycle, tableSample);
	return presetXml("type=\"wavetable\" transpose=\"0\" cents=\"0\" retrigPhase=\"0\" fileName=\"" + path + "\"",
	                 wavePosition);
}

/// A DX7 patch (156 bytes, Dexed's unpacked voice): every operator a steady sine at the note's pitch with no
/// envelope to speak of, operator 1 at full level, the others silent; algorithm 1 (2 modulates 1), no feedback.
struct Dx7Patch {
	std::array<uint8_t, 156> bytes{};
	Dx7Patch() {
		for (int op = 0; op < 6; op++) {
			uint8_t* const o = &bytes[op * 21];
			std::fill_n(o, 7, 99); // rates, levels 1-3; level 4 is 0, so it ends with the note
			o[18] = 1;             // coarse: the note's pitch
			o[20] = 7;             // detune: none
		}
		level(1) = 99;
		std::fill_n(&bytes[126], 8, 99); // the pitch envelope's rates,
		std::fill_n(&bytes[130], 4, 50); // and levels: no bend
		bytes[136] = 1;                  // the operators' phases start together
		bytes[144] = 24;                 // no transpose
		bytes[155] = 0x3F;               // every operator switched on
	}
	/// Operator 1 to 6's level: the patch holds the sixth first.
	uint8_t& level(int op) { return bytes[(6 - op) * 21 + 16]; }
	uint8_t& coarse(int op) { return bytes[(6 - op) * 21 + 18]; }
	uint8_t& algorithm() { return bytes[134]; } // 0 to 31
	uint8_t& feedback() { return bytes[135]; }
	[[nodiscard]] std::string preset(int engineMode = 0) const {
		std::string hex;
		for (uint8_t const byte : bytes) {
			hex += "0123456789ABCDEF"[byte >> 4];
			hex += "0123456789ABCDEF"[byte & 15];
		}
		return presetXml("type=\"dx7\" transpose=\"0\" cents=\"0\" retrigPhase=\"0\" dx7patch=\"" + hex
		                     + "\" dx7enginemode=\"" + std::to_string(engineMode) + "\"",
		                 "0x00000000");
	}
};
} // namespace

TEST_GROUP(WavetableSynth){};

// At the table's first cycle, a sine: the note's pitch, and nothing else to speak of.
TEST(WavetableSynth, AtItsFirstWaveItPlaysThatWaveAtTheNotesPitch) {
	if (noCard()) {
		return;
	}
	PresetFromTheCard preset("WTFIRST", wavetablePreset("0x80000000"));
	auto const heard = preset.play(57);
	Spectrum const spectrum(heard);
	CHECK_TEXT(spectrum.peak() > 1 << 20, "silent, or nearly");
	DOUBLES_EQUAL(0, spectrum.centsFrom(frequencyOf(57)), 2);
	CHECK(spectrum.below(frequencyOf(57), 2) > 50); // dB
	CHECK(spectrum.below(frequencyOf(57), 3) > 50);
}

// At its last, the saw: harmonics at 1/n, each within a dB, in the band the note plays from.
TEST(WavetableSynth, AtItsLastWaveItPlaysThatWavesHarmonics) {
	if (noCard()) {
		return;
	}
	PresetFromTheCard preset("WTLAST", wavetablePreset("0x7FFFFFFF"));
	for (int const note : {45, 57, 69}) {
		Spectrum const spectrum(preset.play(note));
		DOUBLES_EQUAL(0, spectrum.centsFrom(frequencyOf(note)), 2);
		for (int const n : {2, 3, 5, 8}) {
			DOUBLES_EQUAL(20 * std::log10(n), spectrum.below(frequencyOf(note), n), 1);
		}
	}
}

// High up, a band with fewer harmonics is played, which the inverse FFT made: the harmonics it keeps, and no aliases of
// the ones above half the sample rate. The table's own cycle, played this high, would fold most of its 200 back.
TEST(WavetableSynth, HighNotesPlayABandWithoutTheHarmonicsThatWouldAlias) {
	if (noCard()) {
		return;
	}
	PresetFromTheCard preset("WTHIGH", wavetablePreset("0x7FFFFFFF"));
	double const f = frequencyOf(98); // 2349 Hz: 9 harmonics fit
	Spectrum const spectrum(preset.play(98));
	DOUBLES_EQUAL(0, spectrum.centsFrom(f), 2);
	DOUBLES_EQUAL(20 * std::log10(2), spectrum.below(f, 2), 1.5);
	// The harmonics from 10 up, folded back at 44,100 - n f and its like.
	for (int n = 10; n <= 40; n++) {
		double folded = std::fmod(n * f, kRate);
		folded = std::min(folded, kRate - folded);
		double const harmonic = folded / f;
		if (folded < 200 || std::abs(harmonic - std::round(harmonic)) < 0.05) {
			continue; // too near a real harmonic, or DC, to tell from it
		}
		CHECK_TEXT(20 * std::log10(spectrum.at(f) / spectrum.at(folded)) > 45, ("harmonic " + std::to_string(n)).c_str());
	}
}

TEST_GROUP(Dx7Synth){};

// One operator: a sine at the note's pitch, and the note ends once released.
TEST(Dx7Synth, OneOperatorIsASineAtTheNotesPitchAndEnds) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	PresetFromTheCard preset("DXSINE", Dx7Patch().preset());
	for (int const note : {45, 69, 84}) {
		Spectrum const spectrum(preset.play(note));
		CHECK_TEXT(spectrum.peak() > 1 << 20, "silent, or nearly");
		DOUBLES_EQUAL(0, spectrum.centsFrom(frequencyOf(note)), 2);
		CHECK(spectrum.below(frequencyOf(note), 2) > 50);
		CHECK(spectrum.below(frequencyOf(note), 3) > 50);
	}
	DOUBLES_EQUAL(0, preset.tail(), 1 << 12);
}

// Operator 2 modulating operator 1 at the same pitch: FM's sidebands, which land on the note's harmonics. The
// modulation index b sets them all, by Bessel functions. Harmonics 1 and 2 give b; 3 and 4 must then be what it says.
TEST(Dx7Synth, AModulatorGivesTheSidebandsFmTheorySays) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	Dx7Patch patch;
	patch.level(2) = 75;
	PresetFromTheCard preset("DXFM", patch.preset());
	double const f = frequencyOf(57);
	Spectrum const spectrum(preset.play(57));
	DOUBLES_EQUAL(0, spectrum.centsFrom(f), 2);
	// sin(x + b sin x) is the sum over k of J(k, b) sin((1 + k) x), so harmonic n is k = n - 1, and k = -n - 1 folded
	// back onto it: J(n-1, b) - (-1)^(n+1) J(n+1, b).
	auto const harmonic = [](int n, double b) {
		double const folded = std::cyl_bessel_j(n + 1, b);
		return std::abs(std::cyl_bessel_j(n - 1, b) - ((n + 1) % 2 == 0 ? folded : -folded));
	};
	double const second = spectrum.at(2 * f) / spectrum.at(f);
	double b = 0;
	while (b < 1.8 && harmonic(2, b) / harmonic(1, b) < second) {
		b += 0.001;
	}
	printf("\nmodulation index %.3f\n", b);
	CHECK(b > 0.2);
	CHECK(b < 1.8);
	for (int const n : {3, 4}) {
		double const expected = harmonic(n, b) / harmonic(1, b);
		DOUBLES_EQUAL(1, spectrum.at(n * f) / spectrum.at(f) / expected, 0.05);
	}
}

// Every algorithm, with every operator up, in each engine mode the menu offers, renders its note and no more than the
// note's harmonics (all operators are at its pitch).
TEST(Dx7Synth, EveryAlgorithmInEveryEngineModeSounds) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	Dx7Patch patch;
	for (int op = 1; op <= 6; op++) {
		patch.level(op) = 80;
	}
	patch.feedback() = 5;
	double const f = frequencyOf(57);
	double quietest = 1e9;
	for (int mode = 0; mode < 3; mode++) {
		PresetFromTheCard preset("DXALG" + std::to_string(mode), patch.preset(mode));
		DxPatch* const dx = preset.synth->sources[0].dxPatch;
		CHECK(dx != nullptr);
		for (int algorithm = 0; algorithm < 32; algorithm++) {
			dx->params[134] = algorithm;
			dx->updateEngineMode();
			Spectrum const spectrum(preset.play(57, 8192));
			std::string const which = "algorithm " + std::to_string(algorithm + 1) + ", mode " + std::to_string(mode);
			CHECK_TEXT(spectrum.peak() > 1 << 18, which.c_str()); // level 80 is some 14 dB below full
			quietest = std::min(quietest, spectrum.peak());
			double harmonics = 0;
			for (int n = 1; n <= 8; n++) {
				harmonics = std::max(harmonics, spectrum.at(n * f));
			}
			for (int n = 1; n <= 8; n++) {
				CHECK_TEXT(harmonics / spectrum.at((n + 0.5) * f) > 100, which.c_str());
			}
		}
	}
	printf("\nquietest algorithm's peak %.0f\n", quietest);
}

TEST_GROUP(SamplePitchDetection){};

// Choosing a sample for a synth in the browser finds its pitch (Sample::workOutMIDINote()), which runs the 8192-point
// FFT. The time it takes on this machine is printed: it happens on the firmware's thread, between audio routines.
TEST(SamplePitchDetection, FindsTheNoteOfASampleFromTheCard) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	struct Tone {
		char const* name;
		double hz;
		bool saw;
	};
	for (Tone const& tone : {Tone{"P441", 441, false}, Tone{"P110", 110, false}, Tone{"PSAW", 146.83, true},
	                         Tone{"PHIGH", 1318.5, true}}) {
		std::string const path = std::string(kFolder) + "/" + tone.name + ".WAV";
		writeWav(path, 88200, [&tone](uint32_t i) {
			double const phase = 2 * M_PI * tone.hz * i / kRate;
			double sum = std::sin(phase);
			for (int n = 2; tone.saw && n <= 8; n++) {
				sum += std::sin(n * phase) / n;
			}
			return 0.4 * sum;
		});
		MultisampleRange range;
		range.sampleHolder.filePath.set(path.c_str());
		CHECK(range.sampleHolder.loadFile(false, false, true) == Error::NONE);
		auto* const sample = static_cast<Sample*>(range.sampleHolder.audioFile);
		CHECK(sample != nullptr);
		auto const started = std::chrono::steady_clock::now();
		sample->workOutMIDINote(false);
		double const ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
		printf("\n%s: note %.2f, in %.2f ms\n", tone.name, sample->midiNote, ms);
		DOUBLES_EQUAL(69 + 12 * std::log2(tone.hz / 440), sample->midiNote, 0.1);
	}
}
