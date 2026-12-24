// Songs with samples in them, as a user's card has them: WAV files and a song file written to the card, the song loaded
// as one chosen in the load-song UI is, and what it plays rendered offline (offline_render.h). Everything on the card is
// made here. For the tests of sampled synths (sampled_synth_tests.cpp) and of audio clips (audio_clip_tests.cpp, audio_clip_recording_tests.cpp).
#pragma once
#include "CppUTest/TestHarness.h"
#include "allocator_blocks.h"
#include "boot_once.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "host_main.h"
#include "model/song/song.h"
#include "offline_render.h"
#include "playback/playback_handler.h"
#include "spectrum.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#include "ff.h"
}

extern Song* currentSong;

namespace sampled_song {
constexpr char const* kSamples = "SAMPLES/DELUQTST";
constexpr double kRate = 44100;

inline void writeCardFile(std::string const& path, void const* bytes, size_t size) {
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, path.c_str(), FA_WRITE | FA_CREATE_ALWAYS));
	UINT written = 0;
	CHECK_EQUAL(FR_OK, f_write(&file, bytes, size, &written));
	CHECK_EQUAL(size, written);
	CHECK_EQUAL(FR_OK, f_close(&file));
}
inline std::string readCardFile(std::string const& path) {
	FIL file{};
	CHECK_EQUAL(FR_OK, f_open(&file, path.c_str(), FA_READ));
	std::string text(f_size(&file), '\0');
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text.data(), text.size(), &read));
	CHECK_EQUAL(FR_OK, f_close(&file));
	return text;
}
inline void mountTheCard() {
	bootOnce();
	host_main::run(0); // The scheduler's tasks, one of which reads what a song being loaded waits for
	CHECK(StorageManager::initSD() == Error::NONE);
	for (char const* folder : {"SONGS", "SAMPLES", kSamples}) {
		FRESULT const made = f_mkdir(folder);
		CHECK(made == FR_OK || made == FR_EXIST);
	}
}

/// A WAV file's format. A path is given one content only in a run: the firmware keeps the files it has read.
struct SampleFormat {
	int rate = 44100;
	int bits = 16;
	int channels = 1;
};
/// Writes a WAV of this many seconds to the card: value(t, channel) at t seconds, from -1 to 1. Its path.
inline std::string putWav(std::string const& name, double seconds, std::function<double(double, int)> const& value,
                          SampleFormat format = {}) {
	mountTheCard();
	std::vector<uint8_t> wav;
	auto const put = [&wav](uint32_t number, int bytes) {
		for (int i = 0; i < bytes; i++) {
			wav.push_back((number >> (8 * i)) & 0xFF);
		}
	};
	auto const tag = [&wav](char const* four) { wav.insert(wav.end(), four, four + 4); };
	auto const frames = static_cast<uint32_t>(std::lround(seconds * format.rate));
	int const frameBytes = format.channels * format.bits / 8;
	tag("RIFF");
	put(36 + frames * frameBytes, 4);
	tag("WAVE");
	tag("fmt ");
	put(16, 4);
	put(1, 2); // PCM
	put(format.channels, 2);
	put(format.rate, 4);
	put(format.rate * frameBytes, 4);
	put(frameBytes, 2);
	put(format.bits, 2);
	tag("data");
	put(frames * frameBytes, 4);
	double const full = std::pow(2.0, format.bits - 1) - 1;
	for (uint32_t i = 0; i < frames; i++) {
		for (int channel = 0; channel < format.channels; channel++) {
			put(static_cast<uint32_t>(std::lround(full * value(i / double(format.rate), channel))), format.bits / 8);
		}
	}
	std::string const path = std::string(kSamples) + "/" + name + ".WAV";
	writeCardFile(path, wav.data(), wav.size());
	return path;
}
/// A sine at half scale.
inline std::function<double(double, int)> sine(double hz) {
	return [hz](double t, int) { return 0.5 * std::sin(2 * M_PI * hz * t); };
}

/// A song file. A quarter note is 96 ticks, a 4/4 bar 384.
class SongFile {
public:
	explicit SongFile(double bpm = 120) : bpm_(bpm) {}

	/// A synth whose osc1 has these attributes (type, loopMode, reversed, ...) and tags inside it (zone, sampleRanges):
	/// nothing else heard, filters open, a full sustain, a release of next to nothing.
	SongFile& synth(std::string const& osc1Attributes, std::string const& osc1Tags, std::string const& notes,
	                int clipTicks = 384) {
		std::string const n = std::to_string(tracks_++);
		std::string const params =
		    "oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" noiseVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" "
		    "pan=\"0x00000000\" lpfFrequency=\"0x7FFFFFFF\" lpfResonance=\"0x80000000\" hpfFrequency=\"0x80000000\" "
		    "hpfResonance=\"0x80000000\" modFXDepth=\"0x80000000\" delayFeedback=\"0x80000000\" "
		    "reverbAmount=\"0x80000000\" sampleRateReduction=\"0x80000000\" bitCrush=\"0x80000000\" "
		    "waveFold=\"0x80000000\">\n<envelope1 attack=\"0x80000000\" decay=\"0xE6666654\" sustain=\"0x7FFFFFFF\" "
		    "release=\"0x80000000\" />\n";
		instruments_ += "<sound presetName=\"" + n
		                + "\" presetFolder=\"SYNTHS\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" "
		                  "lpfMode=\"24dB\" modFXType=\"none\" maxVoices=\"8\">\n<osc1 "
		                + osc1Attributes + ">\n" + osc1Tags
		                + "</osc1>\n<osc2 type=\"sine\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\" />\n"
		                  "<unison num=\"1\" detune=\"8\" />\n</sound>\n";
		clips_ += "<instrumentClip inKeyMode=\"1\" yScroll=\"35\" instrumentPresetName=\"" + n
		          + "\" instrumentPresetFolder=\"SYNTHS\" isPlaying=\"1\" isSoloing=\"0\" length=\""
		          + std::to_string(clipTicks) + "\" section=\"0\">\n<soundParams " + params + "</soundParams>\n<noteRows>\n"
		          + notes + "</noteRows>\n</instrumentClip>\n";
		return *this;
	}
	/// A row of notes at one pitch, each {start, length} in ticks, at velocity 100.
	static std::string row(int note, std::vector<std::pair<int, int>> const& notes) {
		std::ostringstream data;
		data << "0x" << std::hex << std::uppercase << std::setfill('0');
		for (auto const& [start, length] : notes) {
			data << std::setw(8) << start << std::setw(8) << length << "6414";
		}
		return "<noteRow y=\"" + std::to_string(note) + "\" noteData=\"" + data.str() + "\" />\n";
	}
	/// An audio track with one clip, playing this file from sample `start` to `end`. trackAttributes: such as
	/// clipInstances, for an arrangement.
	SongFile& audioClip(std::string const& path, int start, int end, int clipTicks, std::string const& clipAttributes = "",
	                    std::string const& trackAttributes = "", bool playing = true) {
		std::string const n = "AUDIO" + std::to_string(++tracks_);
		instruments_ += "<audioTrack name=\"" + n + "\" mode=\"Player\" inputChannel=\"none\" outputRecordingIndex=\"-1\" "
		                + trackAttributes + " modFXType=\"none\" lpfMode=\"24dB\" />\n";
		clips_ += "<audioClip trackName=\"" + n + "\" filePath=\"" + path + "\" startSamplePos=\"" + std::to_string(start)
		          + "\" endSamplePos=\"" + std::to_string(end) + "\" attack=\"-2147483648\" priority=\"1\" "
		          + clipAttributes + " isPlaying=\"" + (playing ? "1" : "0") + "\" isSoloing=\"0\" length=\""
		          + std::to_string(clipTicks)
		          + "\" section=\"0\">\n<params volume=\"0x00000000\" pan=\"0x00000000\" reverbAmount=\"0x80000000\" "
		            "modFXDepth=\"0x80000000\" sampleRateReduction=\"0x80000000\" bitCrush=\"0x80000000\">\n"
		            "<delay rate=\"0x00000000\" feedback=\"0x80000000\" />\n<lpf frequency=\"0x7FFFFFFF\" "
		            "resonance=\"0x80000000\" />\n<hpf frequency=\"0x80000000\" resonance=\"0x80000000\" />\n</params>\n"
		            "</audioClip>\n";
		return *this;
	}
	[[nodiscard]] std::string text() const {
		// The tempo: samples a tick, 32.32 fixed point, its fraction written as the signed 32 bits the firmware writes.
		auto const perTick = static_cast<uint64_t>(std::llround(kRate * 60 / (bpm_ * 96) * 4294967296.0));
		return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song firmwareVersion=\"c1.4.0\" "
		       "earliestCompatibleFirmware=\"4.1.0-alpha\" xZoom=\"24\" yScrollSongView=\"-7\" yScrollArrangementView=\"-7\" "
		       "xZoomArrangementView=\"192\" timePerTimerTick=\""
		       + std::to_string(perTick >> 32) + "\" timerTickFraction=\"" + std::to_string(static_cast<int32_t>(perTick))
		       + "\" rootNote=\"0\" inputTickMagnitude=\"2\" swingAmount=\"0\" swingInterval=\"7\" modFXType=\"none\" "
		         "lpfMode=\"24dB\">\n<modeNotes>\n<modeNote>0</modeNote>\n<modeNote>2</modeNote>\n<modeNote>4</modeNote>\n"
		         "<modeNote>5</modeNote>\n<modeNote>7</modeNote>\n<modeNote>9</modeNote>\n<modeNote>11</modeNote>\n"
		         "</modeNotes>\n<songParams reverbAmount=\"0x80000000\" volume=\"0x00000000\" pan=\"0x00000000\" "
		         "modFXDepth=\"0x80000000\" sampleRateReduction=\"0x80000000\" bitCrush=\"0x80000000\" "
		         "compressorThreshold=\"0x00000000\">\n<delay rate=\"0x00000000\" feedback=\"0x80000000\" />\n"
		         "<lpf frequency=\"0x7FFFFFFF\" resonance=\"0x80000000\" />\n<hpf frequency=\"0x80000000\" "
		         "resonance=\"0x80000000\" />\n</songParams>\n<instruments>\n"
		       + instruments_ + "</instruments>\n<sessionClips>\n" + clips_ + "</sessionClips>\n</song>\n";
	}

private:
	double bpm_;
	int tracks_ = 0;
	std::string instruments_;
	std::string clips_;
};

/// Loads the song at this path on the card, as a song chosen in the load-song UI is.
inline void loadSong(std::string const& path) {
	currentSong->setSongFullPath(path.c_str());
	CHECK(openUI(&loadSongUI));
	loadSongUI.performLoad();
}
/// Writes the song to the card and loads it.
inline void loadSong(SongFile const& song) {
	mountTheCard();
	std::string const text = song.text();
	writeCardFile("SONGS/DELUQTST.XML", text.data(), text.size());
	loadSong("SONGS/DELUQTST.XML");
}
/// Saves the song now loaded, as the save-song UI writes it, and loads that. The file saved.
inline std::string saveAndLoadAgain() {
	char const* const path = "SONGS/DELUQTS2.XML";
	f_unlink(path);
	CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
	currentSong->writeToFile();
	CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n", "\n</song>\n")
	      == Error::NONE);
	loadSong(path);
	return readCardFile(path);
}

/// What was heard: each channel's samples, full scale 1, from when the song started.
struct Heard {
	std::vector<double> left;
	std::vector<double> right;

	[[nodiscard]] static size_t at(double seconds) { return static_cast<size_t>(std::lround(seconds * kRate)); }
	/// The left channel between two times.
	[[nodiscard]] std::vector<double> between(double from, double to) const {
		CHECK(at(to) <= left.size());
		return {left.begin() + at(from), left.begin() + at(to)};
	}
	[[nodiscard]] double rms(double from, double to) const {
		double sum = 0;
		auto const part = between(from, to);
		for (double const sample : part) {
			sum += sample * sample;
		}
		return std::sqrt(sum / part.size());
	}
	/// The quietest and the loudest 10 ms in there: a gap shows in the first.
	[[nodiscard]] double quietest(double from, double to) const {
		double least = 1;
		for (double t = from; t + 0.01 <= to; t += 0.005) {
			least = std::min(least, rms(t, t + 0.01));
		}
		return least;
	}
	/// The pitch in there, from its rising zero crossings (the first to the last): exact for a sine.
	[[nodiscard]] double hz(double from, double to) const {
		auto const part = between(from, to);
		double first = -1;
		double last = -1;
		int cycles = 0;
		for (size_t i = 1; i < part.size(); i++) {
			if (part[i - 1] < 0 && part[i] >= 0) {
				double const when = i - part[i] / (part[i] - part[i - 1]);
				if (first < 0) {
					first = when;
				}
				else {
					cycles++;
				}
				last = when;
			}
		}
		return cycles == 0 ? 0 : cycles * kRate / (last - first);
	}
	/// The biggest step between two neighboring samples: a click shows as one bigger than the sound's own.
	[[nodiscard]] double biggestStep(double from, double to) const {
		auto const part = between(from, to);
		double most = 0;
		for (size_t i = 1; i < part.size(); i++) {
			most = std::max(most, std::abs(part[i] - part[i - 1]));
		}
		return most;
	}
};

/// The loaded song, playing, rendered offline. While one exists nothing else renders.
class Playing {
public:
	explicit Playing(bool arrangement = false) {
		AudioEngine::audioRoutineLocked = true;
		currentSong->lastClipInstanceEnteredStartPos = arrangement ? 0 : -1;
		playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
	}
	~Playing() {
		stop();
		render(0.1);
		AudioEngine::audioRoutineLocked = false;
	}
	Playing(Playing const&) = delete;
	Playing& operator=(Playing const&) = delete;

	void stop() {
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
	}
	/// This many more seconds of it, added to what was heard.
	Playing& render(double seconds) {
		size_t const until = heard.left.size() + Heard::at(seconds);
		while (rendered_ < until) {
			if (!offline_render::readWhatWasAskedFor()) {
				FAIL("the card's reads never ended");
			}
			for (StereoSample const& sample : offline_render::window()) {
				ahead_.push_back(offline_render::toCodec(sample.l, AudioEngine::masterVolumeAdjustmentL) / 2147483648.0);
				ahead_.push_back(offline_render::toCodec(sample.r, AudioEngine::masterVolumeAdjustmentR) / 2147483648.0);
				rendered_++;
			}
		}
		for (size_t i = heard.left.size(); i < until; i++) {
			heard.left.push_back(ahead_[2 * i]);
			heard.right.push_back(ahead_[2 * i + 1]);
		}
		return *this;
	}
	Heard heard;

private:
	size_t rendered_ = 0;
	std::vector<double> ahead_; ///< Every frame rendered, the last window's past the time asked for too
};

/// Fails unless what was heard between these times is this pitch (within 0.4 %, 7 cents) and sounds throughout: no
/// 10 ms of it quieter than half its level.
inline void soundsAs(double hz, Heard const& heard, double from, double to, char const* file, size_t line) {
	double const is = heard.hz(from, to);
	double const level = heard.rms(from, to);
	double const least = heard.quietest(from, to);
	std::ostringstream what;
	what << "from " << from << " s to " << to << " s: " << is << " Hz, expected " << hz << "; level " << level
	     << ", its quietest 10 ms " << least;
	CHECK_TRUE_LOCATION(std::abs(is / hz - 1) < 0.004 && level > 0.01 && least > level / 2, "SOUNDS_AS", "",
	                    what.str().c_str(), file, line);
}
/// Fails unless there is silence between these times.
inline void isSilent(Heard const& heard, double from, double to, char const* file, size_t line) {
	std::string const what = "level " + std::to_string(heard.rms(from, to)) + " from " + std::to_string(from) + " s to "
	                         + std::to_string(to) + " s";
	CHECK_TRUE_LOCATION(heard.rms(from, to) < 1e-4, "IS_SILENT", "", what.c_str(), file, line);
}
#define SOUNDS_AS(hz, heard, from, to) sampled_song::soundsAs(hz, heard, from, to, __FILE__, __LINE__)
#define IS_SILENT(heard, from, to) sampled_song::isSilent(heard, from, to, __FILE__, __LINE__)

/// Takes the memory the firmware's allocator has left, down to blocks of 1 KiB: the sample clusters nothing holds are
/// stolen for it, as on a Deluge whose memory is full.
inline void takeAllMemory(Blocks& blocks) {
	for (uint32_t size : {64 << 10, 16 << 10, 4 << 10, 1 << 10}) {
		while (void* const block = GeneralMemoryAllocator::get().allocLowSpeed(size)) {
			blocks.push_back(block);
		}
	}
}

inline bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}
} // namespace sampled_song
