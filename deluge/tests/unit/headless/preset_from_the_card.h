// A synth preset written to the card, loaded from it by the firmware as the preset browser does, and played: what the
// song's tracks render, or the whole master (the song's effects and what follows them) with throughTheMaster().
#pragma once
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "gui/ui/ui.h"
#include "gui/views/session_view.h"
#include "instruments.h"
#include "processing/engines/audio_engine.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

extern "C" {
#include "ff.h"
}

namespace AudioEngine {
// audio_engine.cpp's own, which its header doesn't declare: a render of the master and where it goes, and the voices
// started this render, which routine_() resets.
void renderAudio(size_t numSamples);
extern std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> renderingMemory;
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
extern volatile int voices_started_this_render;
extern float voiceStartTimeThisRender;
} // namespace AudioEngine

constexpr char const* kFolder = "SAMPLES/DELUQTST";

inline double frequencyOf(int note) {
	return 440 * std::pow(2.0, (note - 69) / 12.0);
}

inline void writeToCard(std::string const& path, void const* bytes, size_t size) {
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, path.c_str(), FA_WRITE | FA_CREATE_ALWAYS));
	UINT written = 0;
	CHECK_EQUAL(FR_OK, f_write(&file, bytes, size, &written));
	CHECK_EQUAL(size, written);
	CHECK_EQUAL(FR_OK, f_close(&file));
}
inline void makeFolder(char const* path) {
	FRESULT const made = f_mkdir(path);
	CHECK(made == FR_OK || made == FR_EXIST);
}
inline void mountTheCard() {
	bootOnce();
	CHECK(StorageManager::initSD() == Error::NONE);
	makeFolder("SAMPLES");
	makeFolder(kFolder);
}

/// A synth preset, as the firmware writes one (Sound::writeToFile()), with the given osc1, and nothing else heard: osc2
/// down, filters open, a full sustain.
inline std::string presetXml(std::string const& osc1Attributes, char const* wavePosition) {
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
	    : booted_((bootOnce(), closeAnyClipView(), currentSong)), world_(std::make_unique<Instruments>()) {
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
		std::vector<double> heard;
		for (auto const& frame : playStereo({note}, frames)) {
			heard.push_back(frame.l);
		}
		return heard;
	}
	/// Notes held together for this many frames, then this many more of them, from both channels.
	std::vector<StereoSample> playStereo(std::vector<int> const& notes, size_t frames = 16384, size_t held = 4096) {
		for (int const note : notes) {
			synth->sendNote(stack_, true, note, mpe_.data(), 0, 100, 0, 0, 0);
			AudioEngine::voices_started_this_render = 0;
		}
		std::vector<StereoSample> heard;
		for (size_t skip = 0; skip < held; skip += mix_.size()) {
			render();
		}
		while (heard.size() < frames) {
			render();
			heard.insert(heard.end(), mix_.begin(), mix_.end());
		}
		for (int const note : notes) {
			synth->sendNote(stack_, false, note, mpe_.data(), 0, 64, 0, 0, 0);
		}
		released_ = true;
		return heard;
	}
	/// From here on what's played is the whole master's: the song's effects and what follows them, as the codec gets it
	/// before the master volume.
	void throughTheMaster() { master_ = true; }
	/// A note on or off now, for a test that ends the sound itself.
	void note(bool on, int code) {
		synth->sendNote(stack_, on, code, mpe_.data(), 0, on ? 100 : 64, 0, 0, 0);
		AudioEngine::voices_started_this_render = 0;
	}
	/// As stopping the song does for each sound.
	void allNotesOff() { synth->allNotesOff(stack_, synth->getArp()); }
	/// Renders this many blocks (128 frames each) and gives the loudest sample of them.
	double loudestOf(int blocks) {
		double peak = 0;
		for (int block = 0; block < blocks; block++) {
			render();
			for (auto const& frame : mix_) {
				peak = std::max({peak, std::abs(static_cast<double>(frame.l)), std::abs(static_cast<double>(frame.r))});
			}
		}
		return peak;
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

	/// The clip's params, the ones the sound plays with.
	ParamManagerForTimeline& params() { return clip_->paramManager; }

	SoundInstrument* synth = nullptr;

private:
	/// The test's own song has no current clip, and a clip view that an earlier test left open draws the current clip while
	/// the card is read (InstrumentClipView::graphicsRoutine(), E369).
	static void closeAnyClipView() {
		if (rootUIIsClipMinderScreen()) {
			changeRootUI(&sessionView);
		}
	}
	void render() {
		mix_.fill({});
		reverb_.fill(0);
		// As the audio routine does before each render, or no voice starts past the firmware's limit.
		AudioEngine::voices_started_this_render = 0;
		AudioEngine::voiceStartTimeThisRender = 0;
		if (master_) {
			AudioEngine::renderAudio(mix_.size());
			std::copy(AudioEngine::renderingMemory.begin(), AudioEngine::renderingMemory.end(), mix_.begin());
			return;
		}
		currentSong->renderAudio(mix_, reverb_.data(), 0);
	}

	Song* booted_;
	std::unique_ptr<Instruments> world_;
	InstrumentClip* clip_ = nullptr;
	ModelStackWithThreeMainThings* stack_ = nullptr;
	bool released_ = false;
	bool master_ = false;
	std::array<int16_t, kNumExpressionDimensions> mpe_{};
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory_{};
	alignas(CACHE_LINE_SIZE) std::array<StereoSample, 128> mix_{};
	alignas(CACHE_LINE_SIZE) std::array<int32_t, 256> reverb_{};
};

inline bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}
