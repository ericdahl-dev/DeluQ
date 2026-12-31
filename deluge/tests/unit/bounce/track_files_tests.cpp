// A song's tracks as files (bounce.h, Options::tracks), through the bounce's interface: a song in, a folder out, whose
// files are read back as another program would read them. The mix they have to add up to is read from the engine itself,
// where it goes on from the tracks to the song's effects: calls of the engine's own that this program's link wraps
// (CMakeLists.txt).
#include "CppUTest/TestHarness.h"
#include "../headless/song_content.h"
#include "bounce.h"
#include "bounce_test_card.h"
#include "definitions.h"
#include "dsp/stereo_sample.h"
#include "exported_audio.h"
#include "exported_set.h"
#include "exported_songs.h"
#include "host_stop.h"
#include "master_record.h"
#include "playback/playback_handler.h"
#include "track_wav.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <span>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <utility>
#include <vector>
extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace AudioEngine {
extern std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> renderingMemory;
}
class GlobalEffectable;
class ModControllableAudio;
class ParamManager;

namespace {
namespace fs = std::filesystem;
using exported::addKit;
using exported::Audio;
using exported::note;
using exported::read;
using exported::replace;
using sampled_song::SongFile;

bool listening = false;
bool started = false; ///< The song: before it, what a song before left may still sound
std::vector<StereoSample> aheadOfTheReverb; ///< The mix of the tracks and HAZE, each render of it
std::vector<StereoSample> withTheReverb;    ///< The same at the song's volume, and the reverb
void hear(std::vector<StereoSample>& into, std::span<StereoSample> buffer) {
	started |= listening && playbackHandler.isEitherClockActive();
	if (started && listening && buffer.data() == AudioEngine::renderingMemory.data()) {
		into.insert(into.end(), buffer.begin(), buffer.end());
	}
}

std::map<std::string, Audio> readFolder(fs::path const& folder) {
	std::map<std::string, Audio> files;
	for (auto const& entry : fs::directory_iterator(folder)) {
		files[entry.path().filename().string()] = read(entry.path());
	}
	return files;
}

/// A song of a bar's clips at 120 BPM (88200 frames a bar), with one of everything a track can be:
/// LEAD, panned hard left, sends to the reverb and to HAZE, whose echo is a beat behind; PAD, ducked by the kick; ECHO, with a delay
/// of its own; BEAT, a kit; VOX, an audio clip; QUIET, with no notes.
/// As an arrangement, PAD comes in the second bar, VOX in the third and ECHO in the fourth, the last.
std::string everything(bool arranged) {
	std::string text = SongFile(120)
	                       .synth("type=\"square\" retrigPhase=\"0\"", "", SongFile::row(69, {{0, 48}, {96, 48}}))
	                       .synth("type=\"triangle\" retrigPhase=\"0\"", "", SongFile::row(57, {{0, 384}}))
	                       .synth("type=\"sine\" retrigPhase=\"0\"", "", SongFile::row(81, {{288, 24}}))
	                       .audioClip("SAMPLES/VOX.WAV", 0, 88200, 384)
	                       .synth("type=\"sine\"", "", "")
	                       .text();
	// Each name is there twice: the track's, and its clip's.
	for (auto const& [from, to] : std::vector<std::pair<std::string, std::string>>{
	         {"\"0\" presetFolder", "\"LEAD\" presetFolder"}, {"\"0\" instrumentPresetFolder", "\"LEAD\" instrumentPresetFolder"},
	         {"\"1\" presetFolder", "\"PAD\" presetFolder"}, {"\"1\" instrumentPresetFolder", "\"PAD\" instrumentPresetFolder"},
	         {"\"2\" presetFolder", "\"ECHO/1\" presetFolder"}, {"\"2\" instrumentPresetFolder", "\"ECHO/1\" instrumentPresetFolder"},
	         {"\"4\" presetFolder", "\"QUIET\" presetFolder"}, {"\"4\" instrumentPresetFolder", "\"QUIET\" instrumentPresetFolder"},
	         {"name=\"AUDIO4\"", "name=\"VOX\""}, {"trackName=\"AUDIO4\"", "trackName=\"VOX\""}}) {
		replace(text, from, to);
	}
	size_t const lead = text.find("instrumentPresetName=\"LEAD\"");
	replace(text, "pan=\"0x00000000\"", "pan=\"0x80000000\"", lead);
	replace(text, "reverbAmount=\"0x80000000\"", "reverbAmount=\"0x20000000\"", lead);
	size_t const pad = text.find("instrumentPresetName=\"PAD\"");
	replace(text, "</soundParams>", "<patchCables>\n<patchCable source=\"compressor\" destination=\"volumePostReverbSend\" "
	                                "amount=\"0x3FFFFFE8\" />\n</patchCables>\n</soundParams>", pad);
	replace(text, "delayFeedback=\"0x80000000\"", "delayFeedback=\"0xD8000000\"", text.find("instrumentPresetName=\"ECHO/1\""));
	addKit(text, "BEAT", {{"KICK", -24, note(0, 24) + note(96, 24) + note(288, 24), "polyphonic=\"poly\" sideChainSend=\"2147483647\""},
	                      {"TICK", 24, note(48, 6) + note(336, 6)}, {"SPARE", 0, ""}});
	text.insert(text.rfind("</song>"), "<deluqHaze mode=\"1\" position1=\"8\" feedback1=\"0\" reverb1=\"0\" />\n"
	                                   "<deluqHazeSends>\n<send track=\"0\" amount=\"100\" />\n</deluqHazeSends>\n");
	if (arranged) {
		// Position, length and clip, 8 hex digits each.
		for (auto const& [track, instance] : std::vector<std::pair<std::string, std::string>>{
		         {"<sound presetName=\"LEAD\"", "0x000000000000030000000000"},
		         {"<sound presetName=\"PAD\"", "0x000001800000030000000001"},
		         {"<sound presetName=\"ECHO/1\"", "0x000004800000018000000002"},
		         {"<audioTrack name=\"VOX\"", "0x000003000000018000000003"},
		         {"<kit presetName=\"BEAT\"", "0x000000000000048000000005"}}) {
			replace(text, track, track + " clipInstances=\"" + instance + "\"");
		}
	}
	return text;
}
constexpr uint64_t kBar = 88200;
constexpr int32_t kSounds = 8388; ///< -60 dBFS of 24 bits
/// The kit's volume is worked out for each drum, so each is rounded: steps of 24 bits.
constexpr int64_t kDrumsOff = 2;
} // namespace

namespace {
bool shortReads = false; ///< A read of an export's file gives half of what was asked for, as a disk may
/// Not the card's image, which armhf's reads by the same name.
bool isAnExports(int fd) {
	std::error_code error;
	return fs::read_symlink("/proc/self/fd/" + std::to_string(fd), error).extension() == ".WAV";
}
}
// NOLINTBEGIN(readability-identifier-naming,bugprone-reserved-identifier): the linker's names
extern "C" {
ssize_t __real_pread64(int fd, void* bytes, size_t count, off64_t at);
ssize_t __wrap_pread64(int fd, void* bytes, size_t count, off64_t at) {
	return __real_pread64(fd, bytes, shortReads && isAnExports(fd) ? (count + 1) / 2 : count, at);
}
void __real__ZN16GlobalEffectable28processFXForGlobalEffectableESt4spanI12StereoSampleLj4294967295EEPiP12ParamManagerRKN5Delay5StateEbi(
    GlobalEffectable* self, std::span<StereoSample> buffer, int32_t* volume, ParamManager* params, void const* delay, bool sounds, int32_t verb);
/// The song's effects begin: the tracks and HAZE are mixed, and nothing else.
void __wrap__ZN16GlobalEffectable28processFXForGlobalEffectableESt4spanI12StereoSampleLj4294967295EEPiP12ParamManagerRKN5Delay5StateEbi(
    GlobalEffectable* self, std::span<StereoSample> buffer, int32_t* volume, ParamManager* params, void const* delay, bool sounds, int32_t verb) {
	hear(aheadOfTheReverb, buffer);
	__real__ZN16GlobalEffectable28processFXForGlobalEffectableESt4spanI12StereoSampleLj4294967295EEPiP12ParamManagerRKN5Delay5StateEbi(
	    self, buffer, volume, params, delay, sounds, verb);
}
void __real__ZN20ModControllableAudio24processSRRAndBitcrushingESt4spanI12StereoSampleLj4294967295EEPiP12ParamManagerf(ModControllableAudio* self, std::span<StereoSample> buffer, int32_t* volume, ParamManager* params, float unit);
/// The reverb is in the mix, and the song's filters have been by, which are open.
void __wrap__ZN20ModControllableAudio24processSRRAndBitcrushingESt4spanI12StereoSampleLj4294967295EEPiP12ParamManagerf(ModControllableAudio* self, std::span<StereoSample> buffer, int32_t* volume, ParamManager* params, float unit) {
	hear(withTheReverb, buffer);
	__real__ZN20ModControllableAudio24processSRRAndBitcrushingESt4spanI12StereoSampleLj4294967295EEPiP12ParamManagerf(self, buffer, volume, params, unit);
}
}
// NOLINTEND(readability-identifier-naming,bugprone-reserved-identifier)

TEST_GROUP(TrackFiles) {
	fs::path share;
	bool loopsMeet = false;
	void setup() override {
		char name[] = "/tmp/track-files-XXXXXX";
		share = mkdtemp(name);
	}
	void teardown() override {
		listening = false;
		shortReads = false;
		fs::remove_all(share);
	}
	bounce::Options options(std::string const& song, char const* folder = "SONG") {
		fs::path const file = share / ".." / (share.filename().string() + ".XML");
		std::ofstream(file, std::ios::binary) << song;
		return {.card = bounceTestCard(), .songFile = file.string(), .tracks = (share / folder).string()};
	}
	bounce::Result run(bounce::Options const& options) {
		putTheSample(options);
		aheadOfTheReverb.clear();
		withTheReverb.clear();
		started = false;
		listening = true;
		auto const result = bounce::run(options);
		listening = false;
		fs::remove(options.songFile);
		return result;
	}
	/// The audio clip's sample goes into the card's snapshot, which the program's first bounce makes.
	void putTheSample(bounce::Options options) {
		static bool there = false;
		if (std::exchange(there, true)) {
			return;
		}
		options.tracks.clear();
		options.out = (share / "first.wav").string();
		options.bars = 0.25;
		CHECK(bounce::run(options).ok);
		fs::remove(options.out);
		f_mkdir("SAMPLES");
		auto const wav = sampled_song::wavFile(2, [](double t, int) { return 0.3 * std::sin(2 * M_PI * 330 * t); });
		sampled_song::writeCardFile("SAMPLES/VOX.WAV", wav.data(), wav.size());
	}
	/// What the song's own volume does to the mix, from the engine: the same song with nothing sent to the reverb.
	double songsVolume(std::string song) {
		for (size_t at = 0; (at = song.find("reverbAmount=\"0x", at)) != std::string::npos; at += 16) {
			song.replace(at + 16, 8, "80000000");
		}
		CHECK(run(options(song, "DRY")).ok);
		fs::remove_all(share / "DRY");
		auto const loudest = std::max_element(aheadOfTheReverb.begin(), aheadOfTheReverb.end(), [](auto const& a, auto const& b) { return std::abs(a.l) < std::abs(b.l); });
		return double(withTheReverb[size_t(loudest - aheadOfTheReverb.begin())].l) / loudest->l;
	}
	/// Fails unless these files add up to the mix ahead of the reverb, in every frame: to the bit, or within this many steps
	/// of 24 bits.
	void addUpToTheMix(std::map<std::string, Audio> const& files, int64_t within = 0) {
		auto const [wrong, most] = offTheMix(files, within);
		CHECK_EQUAL_TEXT(0, wrong, (std::to_string(wrong) + " frames are off, by up to " + std::to_string(most)).c_str());
	}
	static std::pair<size_t, int64_t> offTheMix(std::map<std::string, Audio> const& files, int64_t within) {
		size_t const length = files.begin()->second.left.size();
		std::vector<int64_t> left(length);
		std::vector<int64_t> right(length);
		for (auto const& [name, audio] : files) {
			for (size_t i = 0; name != "REVERB.WAV" && i < length; i++) {
				left[i] += audio.left[i];
				right[i] += audio.right[i];
			}
		}
		// A file's full scale is the mix's 2^27.
		auto const inAFile = [](int32_t mixed) { return int64_t(mixed) * 16 >> 8; };
		CHECK(length <= aheadOfTheReverb.size());
		size_t wrong = 0;
		int64_t most = 0;
		for (size_t i = 0; i < length; i++) {
			StereoSample const& mix = aheadOfTheReverb[i];
			int64_t const off = std::max(std::abs(left[i] - inAFile(mix.l)), std::abs(right[i] - inAFile(mix.r)));
			wrong += off > within;
			most = std::max(most, off);
		}
		return {wrong, most};
	}
};

TEST(TrackFiles, AnArrangementsTracksAndHazeAddUpToTheMix) {
	auto const result = run(options(everything(true)));
	CHECK_TEXT(result.ok, result.error.c_str());
	STRCMP_EQUAL("arrangement end", result.lengthRule.c_str());
	auto const files = readFolder(share / "SONG");
	addUpToTheMix(files, kDrumsOff);
	CHECK(files.at("HAZE.WAV").peak() > kSounds);
}

// The song turned down: the reverb was sent less, as the engine puts the song's volume in what the tracks send. In its file it is as loud, against the
// tracks' files, as in the song.
TEST(TrackFiles, TheReverbsFileIsWhatTheReverbAddsToTheMix) {
	std::string song = everything(true);
	replace(song, "reverbAmount=\"0x80000000\" volume=\"0x00000000\"", "reverbAmount=\"0x80000000\" volume=\"0xC0000000\"");
	double const volume = songsVolume(song);
	CHECK_TEXT(volume < 0.6, std::to_string(volume).c_str());
	auto const result = run(options(song));
	CHECK_TEXT(result.ok, result.error.c_str());
	auto const reverb = read(share / "SONG" / "REVERB.WAV");
	CHECK(reverb.peak() > kSounds);
	double most = 0;
	for (size_t i = 0; i < reverb.left.size(); i++) {
		most = std::max(most, std::abs(withTheReverb[i].l / volume / 16 - aheadOfTheReverb[i].l / 16.0 - reverb.left[i]));
	}
	// The engine's own rounding of the mix is up to 32 of its steps, two of 24 bits.
	CHECK_TEXT(most < 4 / volume, (std::to_string(most) + " steps off, at a volume of " + std::to_string(volume)).c_str());
}

// The song's volume falls to nothing as the second bar begins. The files are without that volume, so the reverb rings on in its file as if
// the volume had stayed, and doesn't end there, nor swell while the volume is low.
TEST(TrackFiles, TheReverbsFileDoesntHaveTheSongsVolumeThatMoves) {
	std::string still = SongFile(120).synth("type=\"square\" retrigPhase=\"0\"", "", SongFile::row(69, {{288, 96}, {960, 48}}), 1152).text();
	replace(still, "<sound presetName=\"0\"", "<sound clipInstances=\"0x000000000000048000000000\" presetName=\"0\"");
	replace(still, "reverbAmount=\"0x80000000\"", "reverbAmount=\"0x20000000\"", still.find("instrumentPresetName=\"0\""));
	auto const reverbOf = [&](char const* volume) {
		std::string song = still;
		replace(song, "reverbAmount=\"0x80000000\" volume=\"0x00000000\"", std::string("reverbAmount=\"0x80000000\" volume=\"0x") + volume + "\"");
		auto const result = run(options(song));
		CHECK_TEXT(result.ok, result.error.c_str());
		Audio const reverb = read(share / "SONG" / "REVERB.WAV");
		fs::remove_all(share / "SONG");
		return reverb;
	};
	Audio const wanted = reverbOf("00000000");
	CHECK(wanted.peak(kBar + 2000, kBar + 8000) > kSounds);
	// Down at once; and to a low level, where it stays.
	for (char const* const moves : {"00000000" "00000000" "00000000" "80000000" "00000180", "00000000" "00000000" "00000000" "A0000000" "00000180"}) {
		Audio const reverb = reverbOf(moves);
		CHECK_TEXT(reverb.left == wanted.left && reverb.right == wanted.right, moves);
	}
}

// The same with the song played from the song view, with nothing arranged.
TEST(TrackFiles, ASessionsTracksAndHazeAddUpToTheMix) {
	auto const result = run(options(everything(false)));
	CHECK_TEXT(result.ok, result.error.c_str());
	STRCMP_EQUAL("loops meet", result.lengthRule.c_str());
	UNSIGNED_LONGLONGS_EQUAL(kBar, result.songFrames);
	addUpToTheMix(readFolder(share / "SONG"), kDrumsOff);
}

// A file has 24 of the engine's 32 bits, so a track may be a step off, and tracks together a step each. Most have nothing below
// those 24 bits; one with a compressor of its own does.
TEST(TrackFiles, ATrackWithACompressorIsWithinAStepOfTheMix) {
	std::string song = everything(true);
	replace(song, "waveFold=\"0x80000000\"", "waveFold=\"0x80000000\" compressorThreshold=\"0x40000000\"", song.find("instrumentPresetName=\"PAD\""));
	auto const result = run(options(song));
	CHECK_TEXT(result.ok, result.error.c_str());
	auto const files = readFolder(share / "SONG");
	addUpToTheMix(files, 6);
}

// The kit fades in, is panned, and is ducked by its own kick: all of it on each drum.
TEST(TrackFiles, AKitsVolumePanAndDuckingAreOnEachOfItsDrums) {
	std::string song = SongFile(120).synth("type=\"triangle\" retrigPhase=\"0\"", "", SongFile::row(57, {{0, 384}})).text();
	addKit(song, "BEAT", {{"KICK", -24, note(0, 24) + note(192, 24), "polyphonic=\"poly\" sideChainSend=\"2147483647\""}, {"LONG", 0, note(0, 380)}, {"HAT", 24, note(96, 48)}},
	       "volume=\"0xC0000000C00000008000000020000000000000C0\" pan=\"0x30000000\" sidechainCompressorVolume=\"0x40000000\" reverbAmount=\"0x80000000\"");
	auto const result = run(options(song));
	CHECK_TEXT(result.ok, result.error.c_str());
	auto const files = readFolder(share / "SONG");
	addUpToTheMix(files, 3);
	LONGS_EQUAL(4, files.size());
	Audio const& drone = files.at("01 BEAT 02 LONG.WAV");
	CHECK(drone.peak(80000, 82000) > kSounds);
	CHECK(drone.peak(500, 1500) < drone.peak(80000, 82000) / 2);                   // turned down
	CHECK(drone.peak(44100 + 500, 44100 + 1000) < drone.peak(80000, 82000) / 2);   // ducked
	int32_t left = 0;
	int32_t right = 0;
	for (size_t i = 80000; i < 82000; i++) {
		left = std::max(left, std::abs(drone.left[i]));
		right = std::max(right, std::abs(drone.right[i]));
	}
	CHECK(left < right);
}

// The closed hat cuts the open one.
TEST(TrackFiles, DrumsThatChokeEachOtherAreChokedInTheirFiles) {
	std::string song = SongFile(120).text();
	addKit(song, "BEAT", {{"OPEN", 0, note(0, 380), "polyphonic=\"choke\" chokeGroup=\"2\""}, {"CLOSED", 12, note(192, 24), "polyphonic=\"choke\" chokeGroup=\"2\""},
	                      {"RIM", 24, note(96, 24), "polyphonic=\"choke\" chokeGroup=\"3\""}});
	auto const result = run(options(song));
	CHECK_TEXT(result.ok, result.error.c_str());
	auto const files = readFolder(share / "SONG");
	addUpToTheMix(files, 3);
	CHECK(files.contains("01 BEAT 01 OPEN.WAV") && files.contains("01 BEAT 02 CLOSED.WAV"));
	Audio const& open = files.at("01 BEAT 01 OPEN.WAV");
	CHECK(open.peak(40000, 44000) > kSounds); // the rim, in another group, didn't cut it
	LONGS_EQUAL(0, open.peak(46000, 80000));
	LONGS_EQUAL(0, files.at("01 BEAT 02 CLOSED.WAV").peak(0, 44000));
}

// What a kit does to all of its drums together can't be told apart: they are without it, and the kit is there as a whole too.
TEST(TrackFiles, AKitWithEffectsOfItsOwnIsThereAsAWholeToo) {
	std::vector<exported::DrumOfAKit> const drums{{"KICK", -12, note(0, 24)}, {"HAT", 24, note(96, 48)}};
	for (std::string const effect : {"<delay rate=\"0x00000000\" feedback=\"0xD8000000\" />", "<lpf frequency=\"0x10000000\" resonance=\"0x80000000\" />"}) {
		std::string song = SongFile(120).synth("type=\"triangle\" retrigPhase=\"0\"", "", SongFile::row(57, {{0, 192}})).text();
		addKit(song, "BEAT", drums, std::string(exported::kPlainKit));
		size_t const kit = song.find("<kitParams ");
		song.replace(song.find(" />", kit), 3, ">\n" + effect + "\n</kitParams>");
		fs::remove_all(share / "SONG");
		auto const result = run(options(song));
		CHECK_TEXT(result.ok, result.error.c_str());
		auto files = readFolder(share / "SONG");
		std::map<std::string, Audio> whole{{"kit", files.at("01 BEAT.WAV")}, {"synth", files.at("02 0.WAV")}};
		addUpToTheMix(whole);
		files.erase("01 BEAT.WAV");
		LONGS_EQUAL(3, files.size());
		CHECK_TEXT(offTheMix(files, 1000).first > 1000, effect.c_str());
	}
}

TEST(TrackFiles, ATrackThatSoundsHasAFileInTheSongViewsOrder) {
	auto const result = run(options(everything(true)));
	CHECK_TEXT(result.ok, result.error.c_str());
	auto const files = readFolder(share / "SONG");
	std::string names;
	for (auto const& [name, audio] : files) {
		names += name + " " + std::to_string(audio.channels) + "\n";
	}
	// The song view shows the song's last track first. QUIET, the second there, makes no sound. One channel only where both
	// are the same: LEAD is panned hard left, and ECHO's delay goes from side to side.
	STRCMP_EQUAL("01 BEAT 01 KICK.WAV 1\n01 BEAT 02 TICK.WAV 1\n03 VOX.WAV 1\n04 ECHO_1.WAV 2\n05 PAD.WAV 1\n06 LEAD.WAV 2\nHAZE.WAV 2\nREVERB.WAV 2\n", names.c_str());
	Audio const& lead = files.at("06 LEAD.WAV");
	CHECK(std::all_of(lead.right.begin(), lead.right.end(), [](int32_t x) { return x == 0; }));
	CHECK(lead.peak() > kSounds);
	std::string told;
	for (auto const& track : result.tracks) {
		told += track.name + "=" + track.file + (track.missing.empty() ? "" : " missing") + (track.clipped ? " clipped" : "") + "\n";
	}
	STRCMP_EQUAL("BEAT, KICK=01 BEAT 01 KICK.WAV\nBEAT, TICK=01 BEAT 02 TICK.WAV\nBEAT, SPARE=\nQUIET=\nVOX=03 VOX.WAV\nECHO/1=04 ECHO_1.WAV\nPAD=05 PAD.WAV\nLEAD=06 LEAD.WAV\n"
	             "REVERB=REVERB.WAV\nHAZE=HAZE.WAV\n", told.c_str());
}

// Where each comes in, worked out by hand: a bar is 88200 frames, 384 ticks.
TEST(TrackFiles, TheFilesStartTogetherAndAreEquallyLongWithTheirTails) {
	auto const result = run(options(everything(true)));
	CHECK_TEXT(result.ok, result.error.c_str());
	UNSIGNED_LONGLONGS_EQUAL(4 * kBar, result.songFrames);
	auto const files = readFolder(share / "SONG");
	for (auto const& [name, audio] : files) {
		UNSIGNED_LONGLONGS_EQUAL_TEXT(result.frames, audio.left.size(), name.c_str());
		CHECK_TEXT(audio.peak(audio.left.size() - 1) < 4096, name.c_str()); // -66 dBFS
	}
	UNSIGNED_LONGS_EQUAL(0, files.at("06 LEAD.WAV").starts());
	DOUBLES_EQUAL(1 * kBar, files.at("05 PAD.WAV").starts(), 2500); // the kick there ducks it
	DOUBLES_EQUAL(2 * kBar, files.at("03 VOX.WAV").starts(), 100);
	DOUBLES_EQUAL(3 * kBar + 288 * kBar / 384, files.at("04 ECHO_1.WAV").starts(), 100);
	for (auto const& track : result.tracks) {
		CHECK_FALSE_TEXT(track.cutOff, track.name.c_str());
	}
	// The last echo, and the reverb, are still heard after the song's end.
	CHECK(result.frames > 4 * kBar + 4410);
	CHECK(result.frames < 4 * kBar + 20 * 44100);
	CHECK(files.at("04 ECHO_1.WAV").peak(4 * kBar) > kSounds);
}

TEST(TrackFiles, ATailGivenIsThatLong) {
	auto wanted = options(everything(false));
	wanted.bars = 1.5;
	wanted.tailSeconds = 0.25;
	auto const result = run(wanted);
	CHECK_TEXT(result.ok, result.error.c_str());
	for (auto const& [name, audio] : readFolder(share / "SONG")) {
		UNSIGNED_LONGLONGS_EQUAL_TEXT(kBar + kBar / 2 + 11025, audio.left.size(), name.c_str());
	}
}

TEST(TrackFiles, ASongWithoutAnArrangementLastsUntilItsLoopsMeet) {
	auto const bars = [&](SongFile const& song, std::function<void(std::string&)> const& change = {}) {
		std::string text = song.text();
		if (change) {
			change(text);
		}
		auto wanted = options(text);
		wanted.tailSeconds = 0;
		auto const result = run(wanted);
		CHECK_TEXT(result.ok, result.error.c_str());
		fs::remove_all(share / "SONG");
		loopsMeet = result.loopsMeet;
		return double(result.songFrames) / kBar;
	};
	auto const synth = [](std::vector<int> const& lengths) {
		SongFile song(120);
		for (int const ticks : lengths) {
			song.synth("type=\"sine\"", "", SongFile::row(69, {{0, 24}}), ticks);
		}
		return song;
	};
	DOUBLES_EQUAL(6, bars(synth({768, 1152})), 0);
	CHECK(loopsMeet);
	// One that isn't on isn't waited for.
	DOUBLES_EQUAL(2, bars(synth({768, 1152}), [](std::string& text) { replace(text, "isPlaying=\"1\"", "isPlaying=\"0\"", text.find("length=\"768\"")); }), 0);
	// A row with a length of its own, of three beats in a bar's clip; a clip that goes there and back.
	DOUBLES_EQUAL(3, bars(synth({384}), [](std::string& text) { replace(text, "<noteRow ", "<noteRow length=\"288\" "); }), 0);
	DOUBLES_EQUAL(2, bars(synth({384}), [](std::string& text) { replace(text, "isPlaying=\"1\"", "isPlaying=\"1\" sequenceDirection=\"pingpong\""); }), 0);
	// A note that plays the second round of every four, beside one of every three: in no round but the twelfth has all been heard.
	auto const everySoOften = [](std::string const& condition) {
		return SongFile(120).synth("type=\"sine\"", "", exported::row(69, note(0, 24)) + "<noteRow y=\"81\" noteDataWithSplitProb=\"0x00000060000000186440140"
		                                                     + condition + "00\" />\n");
	};
	DOUBLES_EQUAL(4, bars(everySoOften("402")), 0);
	CHECK(loopsMeet);
	SongFile both = everySoOften("402");
	both.synth("type=\"sine\"", "", "<noteRow y=\"81\" noteDataWithSplitProb=\"0x0000006000000018644014030400\" />\n");
	DOUBLES_EQUAL(12, bars(both), 0);
	// 5, 7 and 9 bars meet after 315.
	DOUBLES_EQUAL(64, bars(synth({5 * 384, 7 * 384, 9 * 384})), 0);
	CHECK_FALSE(loopsMeet);
}

// The kick is heard in the pad's file: it ducks it.
TEST(TrackFiles, ADuckedTrackIsDuckedInItsFile) {
	CHECK(run(options(everything(true))).ok);
	auto const pad = read(share / "SONG" / "05 PAD.WAV");
	int32_t const afterTheKick = pad.peak(2 * kBar + 500, 2 * kBar + 900);
	int32_t const later = pad.peak(2 * kBar + 18000, 2 * kBar + 19000);
	CHECK(later > kSounds);
	CHECK(afterTheKick < later / 2);
}

// One side of the sample is the other's for a second, and then an octave higher.
TEST(TrackFiles, ATrackThatBecomesStereoIsStereoFromItsStart) {
	auto wanted = options(everything(false));
	putTheSample(wanted);
	shortReads = true;
	auto const wav = sampled_song::wavFile(2, [](double t, int channel) {
		return 0.3 * std::sin(2 * M_PI * (channel == 1 && t >= 1 ? 660 : 330) * t); }, {.channels = 2});
	sampled_song::writeCardFile("SAMPLES/TURNS.WAV", wav.data(), wav.size());
	wanted = options(SongFile(120).audioClip("SAMPLES/TURNS.WAV", 0, 88200, 384).text());
	auto const result = run(wanted);
	CHECK_TEXT(result.ok, result.error.c_str());
	auto const files = readFolder(share / "SONG");
	LONGS_EQUAL(2, files.at("01 AUDIO1.WAV").channels);
	CHECK(files.at("01 AUDIO1.WAV").peak(0, 40000) > kSounds);
	addUpToTheMix(files);
}

// A track whose delay feeds itself more than it loses never dies away.
TEST(TrackFiles, ATrackThatNeverEndsIsCutOffAndToldOf) {
	std::string song = SongFile(120).synth("type=\"sine\"", "", SongFile::row(69, {{0, 24}}))
	                       .synth("type=\"sine\"", "", SongFile::row(57, {{0, 24}})).text();
	replace(song, "delayFeedback=\"0x80000000\"", "delayFeedback=\"0x10000000\"");
	auto const result = run(options(song));
	CHECK_TEXT(result.ok, result.error.c_str());
	UNSIGNED_LONGLONGS_EQUAL(kBar + 60 * 44100, result.frames);
	LONGS_EQUAL(4, result.tracks.size());
	STRCMP_EQUAL("0", result.tracks[1].name.c_str());
	CHECK(result.tracks[1].cutOff);
	CHECK_FALSE(result.tracks[0].cutOff);
}

/// The disk, with what went on there, and a file that it won't take.
class WatchedDisk : public master_record::Files {
public:
	std::string refuses;               ///< Part of the name of files whose samples don't fit
	std::string cantSync;              ///< ... that can't be synced
	bool cantRename = false;
	bool cantRemove = false;
	std::string log;                   ///< w: samples written; s: a file synced; r: the folder renamed; f: a folder synced
	std::function<void()> atEach = [] {};
	int create(std::string const& path) override {
		int const fd = files_.create(path);
		names_[fd] = path;
		return fd;
	}
	long write(int fd, void const* bytes, size_t count, uint64_t at) override {
		note(at >= master_record::kWavHeaderBytes ? 'w' : 'h');
		if (at >= master_record::kWavHeaderBytes && has(fd, refuses)) {
			files_.write(fd, bytes, count / 2, at); // a full disk takes part of it
			return std::exchange(half_, true) ? -ENOSPC : long(count / 2);
		}
		return files_.write(fd, bytes, count, at);
	}
	void close(int fd) override { files_.close(fd); }
	int rename(std::string const& from, std::string const& to) override {
		note('r');
		return cantRename ? -EIO : files_.rename(from, to);
	}
	bool exists(std::string const& path) override { return files_.exists(path); }
	bool makeFolder(std::string const& path) override { return files_.makeFolder(path); }
	int sync(int fd) override {
		note('s');
		return has(fd, cantSync) ? -EIO : files_.sync(fd);
	}
	void syncFolder(std::string const& path) override {
		note('f');
		files_.syncFolder(path);
	}
	int truncate(int fd, uint64_t bytes) override { return files_.truncate(fd, bytes); }
	void remove(std::string const& path) override {
		if (!cantRemove) {
			files_.remove(path);
		}
	}

private:
	[[nodiscard]] bool has(int fd, std::string const& name) { return !name.empty() && names_[fd].find(name) != std::string::npos; }
	void note(char what) {
		log += what;
		atEach();
	}
	master_record::Files& files_ = master_record::posixFiles();
	std::map<int, std::string> names_;
	bool half_ = false;
};

TEST(TrackFiles, TheFolderIsHiddenUntilAllIsWrittenAndSynced) {
	auto wanted = options(everything(true));
	WatchedDisk disk;
	bool seen = false;
	disk.atEach = [&] {
		bool const named = disk.log.ends_with("rf");
		for (auto const& entry : fs::directory_iterator(share)) {
			seen |= !named && entry.path().filename().string().front() != '.';
		}
	};
	putTheSample(wanted);
	wanted.files = &disk;
	auto const result = run(wanted);
	CHECK_TEXT(result.ok, result.error.c_str());
	CHECK_FALSE(seen);
	// Every sample is written before anything is synced, and all is synced before the folder has its name.
	size_t const synced = disk.log.find('s');
	CHECK(synced != std::string::npos && disk.log.rfind('w') < synced);
	LONGS_EQUAL(8, std::count(disk.log.begin(), disk.log.end(), 's')); // a file each
	STRCMP_EQUAL("frf", disk.log.substr(disk.log.rfind('s') + 1).c_str());
	LONGS_EQUAL(1, std::distance(fs::directory_iterator(share), {}));
}

TEST(TrackFiles, AFileThatCantBeWrittenIsToldOfByItsTrackAndTheOthersAreThere) {
	auto wanted = options(everything(true));
	putTheSample(wanted);
	for (bool const full : {true, false}) {
		wanted = options(everything(true), full ? "FULL" : "NOSYNC");
		WatchedDisk disk;
		(full ? disk.refuses : disk.cantSync) = "PAD";
		wanted.files = &disk;
		auto const result = run(wanted);
		CHECK_FALSE(result.ok);
		CHECK_TEXT(result.error.find("PAD") != std::string::npos, result.error.c_str());
		for (auto const& track : result.tracks) {
			LONGS_EQUAL_TEXT(track.name == "PAD", !track.missing.empty(), track.name.c_str());
		}
		auto const files = readFolder(wanted.tracks);
		LONGS_EQUAL(7, files.size());
		LONGS_EQUAL(0, files.count("05 PAD.WAV"));
		for (auto const& [name, audio] : files) {
			UNSIGNED_LONGLONGS_EQUAL_TEXT(result.frames, audio.left.size(), name.c_str());
		}
	}
}

TEST(TrackFiles, AHalfWrittenFileThatCantBeRemovedIsToldOf) {
	auto wanted = options(everything(true));
	putTheSample(wanted);
	wanted = options(everything(true));
	WatchedDisk disk;
	disk.refuses = "PAD";
	disk.cantRemove = true;
	wanted.files = &disk;
	auto const result = run(wanted);
	CHECK_FALSE(result.ok);
	CHECK_TEXT(result.error.find("PAD (the disk is full, or a write failed; a broken file of it is left)") != std::string::npos, result.error.c_str());
}

TEST(TrackFiles, AnExportThatFailsOrIsStoppedLeavesNothing) {
	auto wanted = options(everything(true));
	putTheSample(wanted);
	for (std::string const how : {"nothing fits", "no rename", "stopped"}) {
		wanted = options(everything(true));
		WatchedDisk disk;
		if (how == "nothing fits") {
			disk.refuses = ".";
		}
		disk.cantRename = how == "no rename";
		if (how == "stopped") {
			disk.atEach = [] { host_stop::request(); };
		}
		wanted.files = &disk;
		auto const result = run(wanted);
		host_stop::reset();
		CHECK_FALSE_TEXT(result.ok, how.c_str());
		CHECK(!result.error.empty());
		CHECK_TRUE_TEXT(fs::is_empty(share), how.c_str());
	}
}

TEST(TrackFiles, ASilentSongIsAnErrorAndLeavesNothing) {
	auto const result = run(options(SongFile(120).synth("type=\"sine\"", "", "").text()));
	CHECK_FALSE(result.ok);
	CHECK(!result.error.empty());
	CHECK(fs::is_empty(share));
}

TEST(TrackFiles, AFolderThatIsThereIsLeftAlone) {
	fs::create_directory(share / "SONG");
	std::ofstream(share / "SONG" / "MINE.TXT") << "mine";
	auto const result = run(options(everything(true)));
	CHECK_FALSE(result.ok);
	CHECK_TEXT(result.error.find("SONG") != std::string::npos, result.error.c_str());
	LONGS_EQUAL(1, std::distance(fs::directory_iterator(share), {}));
	LONGS_EQUAL(1, std::distance(fs::directory_iterator(share / "SONG"), {}));
}

/// What the set plays with this scene launched, frame by frame from beat 0 on: its loops, but not a muted track's. wholeKits: where a group has a
/// muted track, that one is on and the group's others are muted.
std::pair<std::vector<int64_t>, std::vector<int64_t>> sceneOf(fs::path const& folder, size_t scene, size_t frames, bool wholeKits) {
	std::vector<int64_t> left(frames);
	std::vector<int64_t> right(frames);
	exported::Tag const set = exported::readSet(folder / "SONG.als");
	auto const isMuted = [](exported::Tag const& track) { return track.value("DeviceChain/Mixer/Speaker/Manual") == "false"; };
	std::set<std::string> turned; // the groups
	for (exported::Tag const* track : set.all("AudioTrack")) {
		if (wholeKits && isMuted(*track)) {
			turned.insert(track->value("TrackGroupId"));
		}
	}
	for (exported::Tag const* track : set.all("AudioTrack")) {
		auto const& content = track->at("DeviceChain/MainSequencer/ClipSlotList").inside.at(scene).at("ClipSlot").inside;
		if (content.empty() || isMuted(*track) != turned.contains(track->value("TrackGroupId"))) {
			continue;
		}
		Audio const loop = read(folder / content[0].value("AudioClip/SampleRef/FileRef/RelativePath"));
		for (size_t i = 0; i < frames; i++) {
			left[i] += loop.left[i % loop.left.size()];
			right[i] += loop.right[i % loop.right.size()];
		}
	}
	return {left, right};
}

// Section 1: a lead of two bars that sends to the reverb and to HAZE, a pad that the kit's kick ducks, and a kit of a bar whose snare sends to
// the reverb. Section 2: the lead and the kit, whose filter is half shut there, so the whole kit is in the set too. What the set plays of it, against the engine's own mix with the reverb in it, at the
// volume that the tracks have ahead of the song's. The difference is what the report says: 66 dB under full scale at most.
TEST(TrackFiles, ASceneOfTheSetAddsUpToTheSongsScene) {
	std::string song = SongFile(240).synth("type=\"square\" retrigPhase=\"0\"", "", SongFile::row(69, {{0, 48}, {480, 48}}), 768)
	                       .synth("type=\"triangle\" retrigPhase=\"0\"", "", SongFile::row(57, {{0, 192}, {192, 190}})).text();
	size_t const lead = song.find("instrumentPresetName=\"0\"");
	replace(song, "reverbAmount=\"0x80000000\"", "reverbAmount=\"0x20000000\"", lead);
	replace(song, "pan=\"0x00000000\"", "pan=\"0xD0000000\"", lead);
	replace(song, "reverbAmount=\"0x80000000\" volume=\"0x00000000\"", "reverbAmount=\"0x80000000\" volume=\"0xE0000000\""); // the song's
	replace(song, "</soundParams>", "<patchCables>\n<patchCable source=\"compressor\" destination=\"volumePostReverbSend\" amount=\"0x3FFFFFE8\" />\n"
	                                "</patchCables>\n</soundParams>", song.find("instrumentPresetName=\"1\""));
	std::vector<exported::DrumOfAKit> const drums{{"KICK", -24, note(0, 24) + note(192, 24), "polyphonic=\"poly\" sideChainSend=\"2147483647\""},
	                                              {"SNARE", 5, note(96, 12), "polyphonic=\"poly\"", "reverbAmount=\"0x30000000\""}, {"HAT", 24, note(48, 6)}};
	addKit(song, "BEAT", drums, "volume=\"0xF0000000\" pan=\"0x20000000\" reverbAmount=\"0x80000000\"");
	size_t const from = song.find("<instrumentClip ");
	std::string another = song.substr(from, song.find("</instrumentClip>\n", from) + 18 - from);
	replace(another, "section=\"0\"", "section=\"1\"");
	replace(another, "isPlaying=\"1\"", "isPlaying=\"0\"");
	std::string dulled = exported::kitClip("BEAT", drums, 384, 1, exported::kPlainKit);
	dulled.replace(dulled.find(" />", dulled.find("<kitParams ")), 3, ">\n<lpf frequency=\"0x10000000\" resonance=\"0x80000000\" />\n</kitParams>");
	song.insert(song.find("</sessionClips>"), another + dulled);
	song.insert(song.rfind("</song>"), "<deluqHaze mode=\"1\" position1=\"8\" feedback1=\"0\" reverb1=\"0\" />\n"
	                                   "<deluqHazeSends>\n<send track=\"0\" amount=\"100\" />\n</deluqHazeSends>\n");
	double const volume = songsVolume(song);
	auto wanted = options(song, "OUT");
	fs::path const file = share / "SONG.XML";
	fs::rename(wanted.songFile, file);
	wanted.songFile = file.string();
	wanted.clips = true;
	auto const exported = run(wanted);
	CHECK_TEXT(exported.ok, exported.error.c_str());

	constexpr size_t kPeriod = 2 * kBar / 2; // of two bars
	for (auto const& [section, wholeKits] : std::vector<std::pair<int, bool>>{{0, false}, {0, true}, {1, true}}) {
		// The song with this section on, played for so long that everything has come round.
		std::string alone = song;
		for (size_t at = 0; (at = alone.find("isPlaying=\"", at)) != std::string::npos; at += 12) {
			size_t const end = alone.find('>', at);
			alone[at + 11] = alone.substr(at, end - at).find("section=\"" + std::to_string(section) + "\"") != std::string::npos ? '1' : '0';
		}
		auto played = options(alone, "PLAYED");
		played.bars = 24;
		played.tailSeconds = 0;
		auto const result = run(played);
		CHECK_TEXT(result.ok, result.error.c_str());
		fs::remove_all(share / "PLAYED");
		auto const [left, right] = sceneOf(share / "OUT", size_t(section), kPeriod, wholeKits);
		int64_t most = 0;
		int64_t loudest = 0;
		for (size_t i = 0; i < kPeriod; i++) {
			StereoSample const& mix = withTheReverb[10 * kPeriod + i];
			most = std::max({most, std::abs(left[i] - std::llround(mix.l / volume / 16)), std::abs(right[i] - std::llround(mix.r / volume / 16))});
			loudest = std::max(loudest, std::abs(left[i]));
		}
		CHECK_TEXT(loudest > (1 << 19), std::to_string(loudest).c_str());
		CHECK_TEXT(most < 4204, ("section " + std::to_string(section + 1) + " is off by up to " + std::to_string(most) + " steps of 24 bits").c_str());
	}
}

// A power cut leaves a hidden folder with files in it. The next export beside it removes that, but neither one that is still
// being written by another export, nor a finished one, nor what isn't an export's, whatever their names.
TEST(TrackFiles, WhatAPowerCutLeftIsRemovedByTheNextExport) {
	auto wanted = options(everything(true));
	putTheSample(wanted);
	fs::path const cut = share / "CUT"; // what was there when the first sample was written
	std::string hidden;
	WatchedDisk disk;
	disk.atEach = [&] {
		if (hidden.empty() && disk.log.ends_with('w')) {
			fs::path const writing = fs::directory_iterator(share)->path();
			hidden = writing.filename().string();
			fs::copy(writing, cut);
		}
	};
	wanted = options(everything(true));
	wanted.files = &disk;
	CHECK(run(wanted).ok);
	CHECK(hidden.front() == '.' && hidden.find("SONG") != std::string::npos);
	std::string const ending = hidden.substr(hidden.find("SONG") + 4);
	fs::path const left = share / (".OLD" + ending);
	fs::path const busy = share / (".BUSY" + ending);
	fs::path const others = share / (".MINE" + ending);
	fs::copy(cut, left);
	fs::create_directory(others);
	std::ofstream(others / "01 LEAD.WAV") << "RIFF";
	std::string const kept = ".KEPT" + ending;
	CHECK(run(options(everything(true), kept.c_str())).ok);
	CHECK_FALSE(fs::exists(left));
	fs::copy(cut, left);
	fs::copy(cut, busy);
	int const held = ::open(busy.c_str(), O_RDONLY | O_DIRECTORY);
	CHECK_EQUAL(0, ::flock(held, LOCK_EX | LOCK_NB));
	fs::remove_all(share / "SONG");
	auto const result = run(options(everything(true)));
	::close(held);
	CHECK_TEXT(result.ok, result.error.c_str());
	CHECK_FALSE(fs::exists(left));
	CHECK(!fs::is_empty(busy));
	CHECK(fs::exists(others / "01 LEAD.WAV"));
	CHECK(fs::exists(share / kept / "06 LEAD.WAV"));
	LONGS_EQUAL(8, std::distance(fs::directory_iterator(share / kept), {})); // nothing of ours but the files
}

// Silence takes no room: VOX and ECHO come in late, and end early.
TEST(TrackFiles, SilenceTakesNoRoomOnTheDisk) {
	auto const result = run(options(everything(true)));
	CHECK_TEXT(result.ok, result.error.c_str());
	struct stat64 st{};
	CHECK_EQUAL(0, stat64((share / "SONG" / "03 VOX.WAV").c_str(), &st));
	if (st.st_blocks == 0) {
		return; // a file system that doesn't tell
	}
	CHECK(uint64_t(st.st_blocks) * 512 < uint64_t(st.st_size) / 2);
}

// Eight seconds, of which the first quarter of a second sounds, and the last half on one side only.
TEST(TrackFiles, SilenceAheadOfAStereoSoundTakesNoRoomEither) {
	auto wanted = options(everything(false));
	putTheSample(wanted);
	auto const wav = sampled_song::wavFile(8, [](double t, int channel) {
		return t < 0.25 || (t > 7.5 && channel == 1) ? 0.3 * std::sin(2 * M_PI * 330 * t) : 0; }, {.channels = 2});
	sampled_song::writeCardFile("SAMPLES/LATE.WAV", wav.data(), wav.size());
	wanted = options(SongFile(120).audioClip("SAMPLES/LATE.WAV", 0, 8 * 44100, 4 * 384).text());
	wanted.tailSeconds = 0;
	auto const result = run(wanted);
	CHECK_TEXT(result.ok, result.error.c_str());
	auto const late = read(share / "SONG" / "01 AUDIO1.WAV");
	LONGS_EQUAL(2, late.channels);
	CHECK(late.peak(0, 11025) > kSounds);
	LONGS_EQUAL(0, late.peak(22050, 7 * 44100));
	struct stat64 st{};
	CHECK_EQUAL(0, stat64((share / "SONG" / "01 AUDIO1.WAV").c_str(), &st));
	if (st.st_blocks == 0) {
		return; // a file system that doesn't tell
	}
	CHECK(uint64_t(st.st_blocks) * 512 < uint64_t(st.st_size) / 2);
}

// A sound that is too loud one way only.
TEST(TrackFiles, ATrackTooLoudOnlyUpwardIsToldOf) {
	auto wanted = options(everything(false));
	putTheSample(wanted);
	for (int const way : {1, -1}) {
		auto const wav = sampled_song::wavFile(2, [way](double t, int) { return way * (std::fmod(t * 330, 1) < 0.1 ? 1.0 : -0.1); });
		sampled_song::writeCardFile("SAMPLES/SPIKES.WAV", wav.data(), wav.size());
		std::string song = SongFile(120).audioClip("SAMPLES/SPIKES.WAV", 0, 88200, 384).text();
		replace(song, "<params volume=\"0x00000000\"", "<params volume=\"0x7FFFFFFF\"");
		auto const result = run(options(song));
		CHECK_TEXT(result.ok, result.error.c_str());
		CHECK_TEXT(result.tracks[0].clipped, way > 0 ? "upward" : "downward");
		fs::remove_all(share / "SONG");
	}
}

// The song loads without them, and is silent there.
TEST(TrackFiles, SamplesThatArentThereAreToldOf) {
	auto wanted = options(everything(false));
	putTheSample(wanted);
	wanted = options(SongFile(120).synth("type=\"sine\"", "", SongFile::row(57, {{0, 96}})).synth("type=\"sine\"", "", "")
	                     .audioClip("SAMPLES/GONE.WAV", 0, 88200, 384).audioClip("SAMPLES/LOST TOO.WAV", 0, 88200, 384).text());
	auto const result = run(wanted);
	CHECK_FALSE(result.ok);
	STRCMP_EQUAL("samples that aren't on the card, or can't be played: SAMPLES/GONE.WAV, SAMPLES/LOST TOO.WAV", result.error.c_str());
	CHECK(read(share / "SONG" / "04 0.WAV").peak() > kSounds); // what there is, is there
	auto const whole = run(options(SongFile(120).synth("type=\"sine\"", "", SongFile::row(57, {{0, 96}})).synth("type=\"sine\"", "", "").text(), "WHOLE"));
	CHECK_TEXT(whole.ok, whole.error.c_str()); // one that is silent by itself is no fault
}

// The song view's columns count the tracks that play another instrument.
TEST(TrackFiles, ATracksNumberIsItsColumnsBesideMidiTracksToo) {
	std::string song = SongFile(120).synth("type=\"sine\"", "", SongFile::row(57, {{0, 96}})).synth("type=\"sine\"", "", SongFile::row(69, {{0, 96}})).text();
	size_t const second = song.find("<sound presetName=\"1\"");
	song.insert(second, "<midiChannel channel=\"0\" />\n<cvChannel channel=\"0\" />\n");
	for (std::string const kind : {"midiChannel", "cvChannel"}) {
		song.insert(song.find("</sessionClips>"), "<instrumentClip inKeyMode=\"1\" yScroll=\"35\" " + kind + "=\"0\" isPlaying=\"1\" isSoloing=\"0\" "
		                                          "length=\"384\" section=\"0\">\n<noteRows>\n" + SongFile::row(60, {{0, 24}}) + "</noteRows>\n</instrumentClip>\n");
	}
	auto const result = run(options(song));
	CHECK_TEXT(result.ok, result.error.c_str());
	STRCMP_EQUAL("01 1.WAV", result.tracks[0].file.c_str());
	STRCMP_EQUAL("04 0.WAV", result.tracks[1].file.c_str());
}

// Four bars, at 120 BPM at first and from the second bar on at 60: the last note begins after 13 s.
TEST(TrackFiles, AnArrangementWhoseTempoChangesIsWhole) {
	std::string song = SongFile(120).synth("type=\"sine\" retrigPhase=\"0\"", "", SongFile::row(69, {{3 * 384 + 288, 48}}), 4 * 384).text();
	replace(song, "<sound presetName=\"0\"", "<sound clipInstances=\"0x000000000000060000000000\" presetName=\"0\"");
	// Hundredths of a BPM: 12000 at the start, 6000 from tick 384 on.
	replace(song, "<songParams ", "<songParams tempo=\"0x00002EE000002EE00000000000001770" "00000180\" ");
	auto wanted = options(song);
	wanted.tailSeconds = 0;
	auto const result = run(wanted);
	CHECK_TEXT(result.ok, result.error.c_str());
	DOUBLES_EQUAL(2 + 3 * 4, result.songFrames / 44100.0, 0.02);
	DOUBLES_EQUAL(2 + 2 * 4 + 3, read(share / "SONG" / "01 0.WAV").starts() / 44100.0, 0.02);
	wanted = options(song, "MIX");
	wanted.out = (share / "mix.wav").string();
	wanted.tracks.clear();
	auto const mix = bounce::run(wanted);
	CHECK_TEXT(mix.ok, mix.error.c_str());
	DOUBLES_EQUAL(2 + 3 * 4, mix.songFrames / 44100.0, 0.02);
}

// The same song: 8 s at the tempo it starts with, 14 s as it plays. WAVs that hold 12 s can't have it, nor its last seconds and a tail.
TEST(TrackFiles, AnArrangementThatGetsTooLongAsItSlowsDownIsAnErrorAndLeavesNothing) {
	std::string song = SongFile(120).synth("type=\"sine\" retrigPhase=\"0\"", "", SongFile::row(69, {{3 * 384 + 288, 48}}), 4 * 384).text();
	replace(song, "<sound presetName=\"0\"", "<sound clipInstances=\"0x000000000000060000000000\" presetName=\"0\"");
	replace(song, "<songParams ", "<songParams tempo=\"0x00002EE000002EE00000000000001770" "00000180\" ");
	for (bool const mix : {false, true}) {
		for (int const tail : {0, 3}) {
			auto wanted = options(song);
			wanted.tailSeconds = tail;
			wanted.mostFrames = uint64_t(tail == 0 ? 12 : 16) * 44100;
			if (mix) {
				wanted.out = (share / "mix.wav").string();
				wanted.tracks.clear();
			}
			auto const result = bounce::run(wanted);
			CHECK_FALSE(result.ok);
			CHECK_TEXT(result.error.find("4 GB") != std::string::npos && result.error.find("slow") != std::string::npos, result.error.c_str());
			CHECK(fs::is_empty(share));
			fs::remove(wanted.songFile);
		}
	}
	// Room to the frame is enough.
	auto wanted = options(song);
	wanted.tailSeconds = 1;
	wanted.mostFrames = uint64_t(15.05 * 44100);
	auto const result = bounce::run(wanted);
	fs::remove(wanted.songFile);
	CHECK_TEXT(result.ok, result.error.c_str());
}

// Whatever made it so long, a header never has a size that its 32 bits can't hold.
TEST(TrackFiles, AFileOverTheFormatsSizeIsMissingAndNotWrong) {
	fs::path const path = share / "LONG.WAV";
	bounce::TrackWav wav(master_record::posixFiles(), path.string());
	std::vector<StereoSample> frame(1);
	frame[0].l = 1 << 30;
	frame[0].r = 1 << 29;
	wav.write(frame.data(), 1);
	wav.flush();
	wav.close(master_record::kMaxWavDataBytes / 6 + 1);
	CHECK_TEXT(wav.failed().find("4 GB") != std::string::npos, wav.failed().c_str());
	CHECK_FALSE(fs::exists(path));
}

TEST(TrackFiles, ATrackTooLoudForAFileIsToldOf) {
	auto wanted = options(everything(false));
	putTheSample(wanted);
	auto const wav = sampled_song::wavFile(2, [](double t, int) { return std::sin(2 * M_PI * 330 * t); });
	sampled_song::writeCardFile("SAMPLES/LOUD.WAV", wav.data(), wav.size());
	std::string song = SongFile(120).synth("type=\"sine\"", "", SongFile::row(57, {{0, 96}}))
	                       .audioClip("SAMPLES/LOUD.WAV", 0, 88200, 384).text();
	replace(song, "<params volume=\"0x00000000\"", "<params volume=\"0x7FFFFFFF\"");
	auto const result = run(options(song));
	CHECK_TEXT(result.ok, result.error.c_str());
	CHECK(result.tracks[0].clipped);
	CHECK_FALSE(result.tracks[1].clipped);
}

TEST(TrackFiles, AMixAndTracksAtOnceAreRefused) {
	auto wanted = options(everything(true));
	wanted.out = (share / "mix.wav").string();
	CHECK_FALSE(run(wanted).ok);
	CHECK(fs::is_empty(share));
}
