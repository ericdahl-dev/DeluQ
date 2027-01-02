// What a song has where its file doesn't say (Dex igp99y1w): always the same, whatever the memory held that the song, its
// tracks and its clips are made in. Each song here is loaded in memory full of zeros, and in memory full of noise
// (filled_memory.h). What a save writes and what sounds must be the same, or a constructor leaves a member unset that the
// reader sets only when the file has its tag.
#include "sampled_song.h"
#include "dsp/dx/dx7note.h"
#include "dsp/timestretch/time_stretcher.h"
#include "filled_memory.h"
#include "memory/fast_allocator.h"
#include "memory/object_pool.h"
#include "model/voice/voice.h"
#include "model/voice/voice_sample.h"
#include "processing/engines/audio_engine.h"
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

using namespace sampled_song;
using Memory = filled_memory::Fill;

namespace {
std::string const kNow = "firmwareVersion=\"c1.4.0\" earliestCompatibleFirmware=\"4.1.0-alpha\"";

/// What a song of leastSaid() has besides.
struct Said {
	std::string version = kNow;
	std::string songTags;
	std::string clipLength = "length=\"384\"";
	std::string osc1 = "type=\"square\"";
	std::string synth;       ///< tags of the synth
	std::string synthParams = "lpfFrequency=\"0x7FFFFFFF\""; ///< attributes of its params, in its clip
	std::string row;         ///< attributes of its row of notes
};
/// A song file with one of every kind of track and clip, and as little said of each as makes it one.
std::string leastSaid(Said const& said) {
	std::string const notes = "noteData=\"0x00000000000000606414" "000000C0000000606414\"";
	// Enough to be heard
	auto const params = [](std::string const& more) {
		return "<soundParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" reverbAmount=\"0x20000000\" " + more
		       + ">\n<envelope1 attack=\"0x80000000\" decay=\"0xE6666654\" sustain=\"0x7FFFFFFF\" release=\"0x80000000\" />\n"
		         "</soundParams>\n";
	};
	std::string const row = "<noteRow y=\"60\" " + said.row + notes + " />\n";
	auto const clip = [&said](std::string const& attributes, std::string const& tags, std::string const& rows) {
		return "<instrumentClip isPlaying=\"1\" " + said.clipLength + " " + attributes + ">\n" + tags + "<noteRows>\n" + rows
		       + "</noteRows>\n</instrumentClip>\n";
	};
	return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song " + said.version + " timePerTimerTick=\"230\" inputTickMagnitude=\"2\">\n" + said.songTags
	       + "<instruments>\n<sound presetName=\"0\" presetFolder=\"SYNTHS\" clipInstances=\"0x000000000000018000000000\">\n"
	         "<osc1 "
	       + said.osc1 + " />\n" + said.synth
	       + "</sound>\n<kit presetName=\"K\" presetFolder=\"KITS\">\n<soundSources>\n"
	         "<sound name=\"A\" sideChainSend=\"2147483647\"><osc1 type=\"sine\" /></sound>\n"
	         "<sound name=\"B\"><osc1 type=\"triangle\" /><defaultParams oscAVolume=\"0x7FFFFFFF\" /></sound>\n"
	         "<midiOutput channel=\"1\" note=\"40\" />\n<gateOutput channel=\"1\" />\n</soundSources>\n</kit>\n"
	         "<midiChannel midiChannel=\"0\" />\n<cvChannel channel=\"0\" />\n<audioTrack name=\"AUDIO1\" />\n"
	         "</instruments>\n<sessionClips>\n"
	       + clip("instrumentPresetName=\"0\" instrumentPresetFolder=\"SYNTHS\"",
	              params(said.synthParams), row)
	       + clip("instrumentPresetName=\"K\" instrumentPresetFolder=\"KITS\"", "<kitParams volume=\"0x00000000\" />\n",
	              "<noteRow drumIndex=\"0\" " + notes + ">" + params("lpfFrequency=\"0x7FFFFFFF\"") + "</noteRow>\n<noteRow drumIndex=\"1\" "
	                  + notes + " />\n<noteRow drumIndex=\"2\" " + notes + " />\n<noteRow drumIndex=\"3\" " + notes + " />\n")
	       + clip("midiChannel=\"0\"", "", row) + clip("cvChannel=\"0\"", "", row) + "<audioClip trackName=\"AUDIO1\" isPlaying=\"1\" "
	       + said.clipLength + " />\n</sessionClips>\n</song>\n";
}

/// The voices to come are made in the memory that is given out while this lives. The engine keeps the memory of 48 from its
/// start, for the ones after them.
class NewVoices {
public:
	NewVoices() { letGoOfTheirMemory(); }
	~NewVoices() {
		letGoOfTheirMemory();
		AudioEngine::VoicePool::get().repopulate();
		AudioEngine::VoiceSamplePool::get().repopulate();
		AudioEngine::TimeStretcherPool::get().repopulate();
	}
	NewVoices(NewVoices const&) = delete;
	NewVoices& operator=(NewVoices const&) = delete;

private:
	static void letGoOfTheirMemory() {
		AudioEngine::killAllVoices();
		AudioEngine::VoicePool::get().clear();
		AudioEngine::VoiceSamplePool::get().clear();
		AudioEngine::TimeStretcherPool::get().clear();
		deluge::memory::ObjectPool<DxVoice, deluge::memory::fast_allocator>::get().clear();
	}
};

struct Loaded {
	std::string file;
	std::vector<double> heard; ///< left
	std::vector<double> right;
};
/// The song, loaded in memory filled with this: the file that a save then writes, and what it plays.
Loaded loadedIn(Memory fill, std::string const& song, double seconds) {
	mountTheCard();
	writeCardFile("SONGS/DELUQTST.XML", song.data(), song.size());
	Loaded loaded;
	jcong = 380116160; // what each load draws at random (the clips' colors, the arpeggiators' patterns) is the same
	filled_memory::With const filled(fill);
	loadSong(std::string("SONGS/DELUQTST.XML"));
	CHECK_EQUAL(5, currentSong->sessionClips.getNumElements()); // and not refused
	loaded.file = saveOnly();
	NewVoices const inIt;
	Playing playing;
	playing.render(seconds);
	loaded.heard = playing.heard.left;
	loaded.right = playing.heard.right;
	return loaded;
}
/// The lines that differ, for a failing test's message.
std::string differences(std::string const& zeros, std::string const& noise) {
	std::istringstream first(zeros);
	std::istringstream second(noise);
	std::string text;
	while (first || second) {
		std::string was;
		std::string is;
		std::getline(first, was);
		std::getline(second, is);
		if (was != is) {
			text += "zeros: " + was + "\nnoise: " + is + "\n";
		}
	}
	return text.substr(0, 2000);
}
void isTheSameInAnyMemory(Said const& said) {
	std::string const song = leastSaid(said);
	loadedIn(Memory::nothing, song, 0.1); // what the engine keeps from the song before is this song's in both
	Loaded const zeros = loadedIn(Memory::zeros, song, 1);
	Loaded const noise = loadedIn(Memory::noise, song, 1);
	std::string const saved = differences(zeros.file, noise.file);
	CHECK_TEXT(saved.empty(), ("saved:\n" + saved).c_str());
	CHECK(std::ranges::max(zeros.heard) > 0.01);
	auto const differs = std::ranges::mismatch(zeros.heard, noise.heard).in1;
	CHECK_TEXT(differs == zeros.heard.end(),
	           ("sounds different from sample " + std::to_string(differs - zeros.heard.begin()) + " on").c_str());
}
} // namespace

TEST_GROUP(UnsetSongValues) {
	// The song with an arpeggiator and effects still sounds now and then once it is stopped and its delay is emptied. None of these
	// is left loaded for the next test
	void teardown() override {
		if (std::getenv("HEADLESS_CARD") != nullptr) {
			loadSong(SongFile(120));
		}
	}
};

TEST(UnsetSongValues, ASongThatSaysLittle) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	isTheSameInAnyMemory({});
}
TEST(UnsetSongValues, AnOldFirmwaresSong) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	isTheSameInAnyMemory({.version = "firmwareVersion=\"1.3.0\""});
}
// Ducked by an amount of its own, the reverb doesn't take the times of the sound with the most of it
TEST(UnsetSongValues, AReverbDuckedByHandWithNoTimes) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	isTheSameInAnyMemory({.songTags = "<reverb><compressor volume=\"1073741824\" /></reverb>\n"});
}
// Dex 4z1zi3ft: nor does a song take from the one loaded before it what its own file doesn't say of the reverb and its ducking
namespace {
/// Every value of the reverb, none of them a new song's. It ducks by hand, and is soon back up.
constexpr char const* kEveryReverbValue =
    "<reverb roomSize=\"1900000000\" dampening=\"200000000\" width=\"200000000\" hpf=\"1500000000\" lpf=\"300000000\" "
    "pan=\"300000000\" model=\"2\"><compressor attack=\"1308976\" release=\"11232\" volume=\"2040109442\" shape=\"1500000000\" "
    "syncLevel=\"7\" /></reverb>\n";
/// Every value again, and each another one. A song that left one out could hand on that of the song before it.
constexpr char const* kOtherReverbValues =
    "<reverb roomSize=\"1000000000\" dampening=\"1500000000\" width=\"2000000000\" hpf=\"0\" lpf=\"2000000000\" pan=\"0\" "
    "model=\"1\"><compressor attack=\"200000\" release=\"3000\" volume=\"-21474836\" shape=\"-601295438\" syncLevel=\"6\" />"
    "</reverb>\n";

/// The song, loaded after this one has played and its last dip is over: where a dip stands is kept over a load.
Loaded loadedAfter(std::string const& before, std::string const& song) {
	loadedIn(Memory::nothing, before, 1);
	{
		Playing silence;
		silence.stop();
		silence.render(2);
	}
	CHECK(AudioEngine::reverbSidechain.status == EnvelopeStage::OFF);
	return loadedIn(Memory::nothing, song, 1);
}
void isTheSameAfterAnySong(std::string const& reverb) {
	std::string const song = leastSaid({.songTags = reverb});
	Loaded const afterPlain = loadedAfter(leastSaid({.songTags = kOtherReverbValues}), song);
	Loaded const afterDucked = loadedAfter(leastSaid({.songTags = kEveryReverbValue}), song);
	std::string const saved = differences(afterPlain.file, afterDucked.file);
	CHECK_TEXT(saved.empty(), (reverb + "saved after a plain song, and after a ducked one:\n" + saved).c_str());
	CHECK(std::ranges::max(afterPlain.heard) > 0.01);
	CHECK_TEXT(afterPlain.heard == afterDucked.heard && afterPlain.right == afterDucked.right,
	           (reverb + "sounds different after a ducked song").c_str());
}
} // namespace
TEST(UnsetSongValues, AReverbIsNotTheLastSongs) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	isTheSameAfterAnySong("");
	isTheSameAfterAnySong("<reverb model=\"1\" />\n");
	isTheSameAfterAnySong("<reverb><compressor volume=\"1073741824\" /></reverb>\n");
}
TEST(UnsetSongValues, NoValueOfAReverbIsTheLastSongs) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	std::string const all = kEveryReverbValue;
	for (char const* const name :
	     {"roomSize", "dampening", "width", "hpf", "lpf", "pan", "model", "attack", "release", "volume", "shape", "syncLevel"}) {
		size_t const from = all.find(std::string(name) + "=\"");
		size_t const value = all.find('"', from) + 1;
		isTheSameAfterAnySong(all.substr(0, from) + all.substr(all.find('"', value) + 1));
	}
}
// The values of a Deluge just switched on: what its first, blank song starts with
TEST(UnsetSongValues, AReverbWithNoDuckingDucksAsANewSongs) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	std::string const saved = loadedAfter(leastSaid({.songTags = kEveryReverbValue}), leastSaid({})).file;
	for (char const* const value : {"attack=\"327244\"", "release=\"936\"", "volume=\"-21474836\"", "shape=\"-601295438\""}) {
		size_t const ducking = saved.find("<compressor", saved.find("<reverb"));
		CHECK(ducking != std::string::npos);
		CHECK_TEXT(saved.substr(ducking, saved.find("/>", ducking) - ducking).find(value) != std::string::npos, value);
	}
}
TEST(UnsetSongValues, ClipsWithNoLength) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	isTheSameInAnyMemory({.clipLength = ""});
}
TEST(UnsetSongValues, EffectsAndAnArpeggiatorWithNoSettings) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	// But for a mod FX: its LFO runs on by the clock while nothing sounds, so no two loads sound the same
	std::string const on = "delayFeedback=\"0x40000000\" delayRate=\"0x10000000\" sampleRateReduction=\"0x20000000\" "
	                       "bitCrush=\"0x20000000\" lpfFrequency=\"0x20000000\" "
	                       "hpfFrequency=\"0xC0000000\" waveFold=\"0x20000000\" compressorThreshold=\"0x40000000\"";
	for (char const* const distortion : {"legacy", "smooth"}) {
		isTheSameInAnyMemory({.synth = "<distortionMode>" + std::string(distortion)
		                               + "</distortionMode>\n",
		                      .synthParams = on,
		                      .row = "length=\"100\" sequenceDirection=\"pingpong\" "});
	}
	isTheSameInAnyMemory({.synth = "<arpeggiator arpMode=\"arp\" />\n", .synthParams = on});
}
namespace {
/// A DX7 patch in hex, as a song has it: every operator at its full level throughout, the last feeding back on itself, and a
/// vibrato from an LFO that no key restarts.
std::string dx7Patch() {
	std::vector<uint8_t> patch;
	for (int op = 0; op < 6; op++) {
		patch.insert(patch.end(), {99, 99, 99, 99, 99, 99, 99, 0, 0, 0, 0, 0, 0, 0, 0, 0, 99, 0, 1, 0, 7});
	}
	uint8_t const algorithm = 31; // each operator heard, and none modulated by another
	uint8_t const feedback = 7;
	uint8_t const keySync = 1; // of the operators
	uint8_t const lfoSpeed = 35;
	uint8_t const pitchDepth = 40;
	uint8_t const sine = 4;
	uint8_t const pitchSensitivity = 7;
	uint8_t const transpose = 24; // none
	patch.insert(patch.end(), {99, 99, 99, 99, 50, 50, 50, 50, algorithm, feedback, keySync, lfoSpeed, 0, pitchDepth, 0, 0, sine,
	                           pitchSensitivity, transpose});
	patch.resize(155, ' '); // its name
	patch.push_back(0x3F);  // all six on
	std::ostringstream hex;
	hex << std::hex << std::uppercase << std::setfill('0');
	for (int const byte : patch) {
		hex << std::setw(2) << byte;
	}
	return hex.str();
}
} // namespace
TEST(UnsetSongValues, ADx7Synth) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	isTheSameInAnyMemory({.osc1 = "type=\"dx7\" dx7patch=\"" + dx7Patch() + "\""});
}

