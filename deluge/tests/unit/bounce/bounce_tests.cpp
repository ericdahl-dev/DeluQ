// The offline bounce (bounce.h), through its interface: a song on a card image in, a WAV file out. Each bounce's WAV is
// read back from the file, as anything playing it would read it.
//
// The card is the headless tests' (HEADLESS_CARD, as pc-suites.sh makes it), copied once for this run and made
// read-only before the first bounce: every bounce here runs from a card it can't write.
//
// The songs: HEADLESS.XML (the card's) renders its synths through Supersaw::render, which is ARM-only (built for the A9
// alone, ../firmware/CMakeLists.txt), so it bounces only in the ARM build (the board, or armhf under qemu-user in CI).
// BOUNCESAW.XML (beside this file) is HEADLESS.XML with the two synths' osc1 a saw, not a supersaw, so a PC bounces
// it; its tempo, time signature, clips and notes are HEADLESS.XML's.
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "bounce.h"
#include "bounce_test_card.h"
#include "host_failure.h"
#include "host_stop.h"
#include "master_record.h"
#include "model/settings/runtime_feature_settings.h"
#include "processing/engines/audio_engine.h"
#include "../headless/song_content.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <unistd.h>
#include <vector>

namespace {
// The song's length, worked out by hand from HEADLESS.XML (and BOUNCESAW.XML, the same but for osc1), not from the
// engine's position arithmetic:
// - timePerTimerTick="275" timerTickFraction="-1610612736": the fraction is the low 32 bits of a 32.32 fixed-point
//   number (Song writes it as (uint32_t)timePerTimerTickBig), so -1610612736 is 0xA0000000 = 0.625: 275.625 samples
//   per tick, i.e. 100 BPM at 44.1 kHz (44100 * 60 / (275.625 * 96) = 100).
// - inputTickMagnitude="2": a 4/4 bar (Song::getBarLength(), 96 ticks at magnitude 0) is 96 << 2 = 384 ticks, a
//   quarter note 96. No timeSignature attribute: 4/4.
// - both clips are length="384": one bar; no clipInstances, so no arrangement: the default length is the clip's loop.
// One bar: 384 * 275.625 = 105,840 frames (2.4 s).
constexpr uint64_t kOneBarFrames = 105840;
constexpr double kOneBarSeconds = 2.4;

// Quieter than this is silence for these songs: -60 dBFS of the ring's 32-bit full scale.
constexpr int32_t kSilent = 2147483647 / 1000;

std::string card;     // this run's read-only copy of the headless tests' card
uint64_t cardHash = 0; // its bytes' hash before any bounce

uint64_t hashOf(std::string const& path) {
	std::ifstream in(path, std::ios::binary);
	uint64_t h = 1469598103934665603ULL; // FNV-1a
	char buffer[65536];
	while (in.read(buffer, sizeof buffer) || in.gcount() > 0) {
		for (std::streamsize i = 0; i < in.gcount(); i++) {
			h = (h ^ (uint8_t)buffer[i]) * 1099511628211ULL;
		}
	}
	return h;
}

std::string sourceDir() {
	return BOUNCE_TEST_SOURCE_DIR; // CMakeLists.txt
}

std::string tempPath(char const* name) {
	return std::string(std::getenv("TMPDIR") != nullptr ? std::getenv("TMPDIR") : "/tmp") + "/bounce-tests-"
	       + std::to_string(getpid()) + "-" + name;
}

// A WAV file as written: its format and its samples, each as the ring's 32-bit value with the low 8 bits zero.
struct Wav {
	bool riff = false;
	uint16_t format = 0, channels = 0, bits = 0;
	uint32_t rate = 0;
	uint64_t frames = 0;
	int32_t peak = 0;
};

uint32_t le(std::vector<uint8_t> const& b, size_t at, int bytes) {
	uint32_t v = 0;
	for (int i = 0; i < bytes; i++) {
		v |= (uint32_t)b[at + i] << (8 * i);
	}
	return v;
}

// The peak counts only frames `from` to `to` (not included).
Wav readWav(std::string const& path, uint64_t from = 0, uint64_t to = UINT64_MAX) {
	std::ifstream in(path, std::ios::binary);
	std::vector<uint8_t> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	Wav wav;
	if (b.size() < 12 || std::string(b.begin(), b.begin() + 4) != "RIFF" || std::string(b.begin() + 8, b.begin() + 12) != "WAVE") {
		return wav;
	}
	wav.riff = le(b, 4, 4) == b.size() - 8;
	for (size_t at = 12; at + 8 <= b.size();) {
		std::string const id(b.begin() + at, b.begin() + at + 4);
		uint32_t const size = le(b, at + 4, 4);
		size_t const body = at + 8;
		if (id == "fmt ") {
			wav.format = le(b, body, 2);
			wav.channels = le(b, body + 2, 2);
			wav.rate = le(b, body + 4, 4);
			wav.bits = le(b, body + 14, 2);
		}
		else if (id == "data") {
			size_t const frameBytes = 6;
			wav.frames = size / frameBytes;
			uint64_t const end = std::min<uint64_t>(size, to == UINT64_MAX ? size : to * frameBytes);
			for (size_t s = body + from * frameBytes; s + 3 <= body + end && s + 3 <= b.size(); s += 3) {
				int32_t const sample = (int32_t)(le(b, s, 3) << 8);
				int32_t const magnitude = sample == INT32_MIN ? INT32_MAX : std::abs(sample);
				wav.peak = std::max(wav.peak, magnitude);
			}
		}
		at = body + size + (size & 1);
	}
	return wav;
}

/// A WAV file's samples, full scale 1.
sampled_song::Heard samplesOf(std::string const& path) {
	std::ifstream in(path, std::ios::binary);
	std::vector<uint8_t> const b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	sampled_song::Heard heard;
	std::string const file(b.begin(), b.end());
	size_t const data = file.find("data");
	CHECK(data != std::string::npos);
	for (size_t at = data + 8; at + 6 <= b.size(); at += 6) {
		heard.left.push_back((int32_t)(le(b, at, 3) << 8) / 2147483648.0);
		heard.right.push_back((int32_t)(le(b, at + 3, 3) << 8) / 2147483648.0);
	}
	return heard;
}

bounce::Options sawSong(char const* out) {
	bounce::Options options;
	options.card = card;
	options.songFile = sourceDir() + "/BOUNCESAW.XML";
	options.out = tempPath(out);
	return options;
}

std::string partOf(std::string const& out) {
	size_t const nameAt = out.find_last_of('/') + 1;
	return out.substr(0, nameAt) + "." + out.substr(nameAt) + ".part";
}

std::vector<uint8_t> putOlderWav(std::string const& path) {
	auto const bytes = sampled_song::wavFile(0.01, sampled_song::sine(440));
	std::ofstream out(path, std::ios::binary);
	out.write(reinterpret_cast<char const*>(bytes.data()), bytes.size());
	out.close();
	CHECK(out.good());
	return bytes;
}

// Real output files, with an error on the file seam after the bounce has started writing samples.
class FailingOutput : public master_record::Files {
public:
	enum class Failure { samples, sync, rename };
	explicit FailingOutput(Failure failure) : failure_(failure) {}
	bool failed = false;
	int create(std::string const& path) override { return files_.create(path); }
	long write(int fd, void const* bytes, size_t count, uint64_t at) override {
		if (failure_ == Failure::samples && at > master_record::kWavHeaderBytes) {
			failed = true;
			return -ENOSPC;
		}
		return files_.write(fd, bytes, count, at);
	}
	void close(int fd) override { files_.close(fd); }
	int rename(std::string const& from, std::string const& to) override {
		if (failure_ == Failure::rename) {
			failed = true;
			return -EIO;
		}
		return files_.rename(from, to);
	}
	bool exists(std::string const& path) override { return files_.exists(path); }
	bool makeFolder(std::string const& path) override { return files_.makeFolder(path); }
	int sync(int fd) override {
		if (failure_ == Failure::sync) {
			failed = true;
			return -EIO;
		}
		return files_.sync(fd);
	}
	void syncFolder(std::string const& path) override { files_.syncFolder(path); }
	int truncate(int fd, uint64_t bytes) override { return files_.truncate(fd, bytes); }
	void remove(std::string const& path) override { files_.remove(path); }

private:
	Failure failure_;
	master_record::Files& files_ = master_record::posixFiles();
};

void checkIsTheFormat(Wav const& wav) {
	CHECK(wav.riff);
	LONGS_EQUAL(1, wav.format); // PCM
	LONGS_EQUAL(2, wav.channels);
	LONGS_EQUAL(44100, wav.rate);
	LONGS_EQUAL(24, wav.bits);
}
} // namespace

std::string const& bounceTestCard() {
	return card;
}

TEST_GROUP(Bounce){};

// Run last (CppUTest runs a group's tests in reverse order of definition, so this one, defined first, runs last): every bounce
// above ran from the read-only card, which is byte for byte what it was.
TEST(Bounce, TheCardImageIsUnchangedByEveryBounce) {
	struct stat st{};
	CHECK(stat(card.c_str(), &st) == 0);
	CHECK_EQUAL(0, (int)(st.st_mode & 0222)); // still read-only
	UNSIGNED_LONGLONGS_EQUAL(cardHash, hashOf(card));
}

// BOUNCEFM18P.XML (beside this file): BOUNCESAW.XML with one synth, played by the hosted engine FM1-8P (hostedEngine="fm1-8p", engine
// patch 0019) with no record of its own, so it plays the tone a new FM1-8P sound starts with, SOUNDTRACK; its clip is
// four slow chords over eight bars. No Deluge Voice plays it: what is heard is the hosted engine through the Sound.
TEST(Bounce, AnFm18pTrackPlaysItsNotesAndRingsOutInTheTail) {
	bounce::Options options;
	options.card = card;
	options.songFile = sourceDir() + "/BOUNCEFM18P.XML";
	options.out = tempPath("fm18p.wav");
	options.tailSeconds = 4;
	auto const result = bounce::run(options);
	CHECK_TEXT(result.ok, result.error.c_str());
	Wav const wav = readWav(options.out);
	checkIsTheFormat(wav);
	UNSIGNED_LONGLONGS_EQUAL(8 * kOneBarFrames + 4 * 44100, wav.frames);
	CHECK_TEXT(wav.peak > kSilent, "the FM1-8P track is silent");
	// each chord sounds, and the last one's release is still out after the song's end
	auto const heard = samplesOf(options.out);
	for (int part = 0; part < 5; part++) {
		size_t const from = part < 4 ? (2 * part + 1) * kOneBarFrames : 8 * kOneBarFrames + 4410;
		double loudest = 0;
		for (size_t i = from; i < from + 22050; i++) {
			loudest = std::max(loudest, std::abs(heard.left[i]));
		}
		CHECK_TEXT(loudest > 0.001, part < 4 ? "a chord is silent" : "no release after the song's end");
	}
	if (getenv("FM18P_KEEP_CLIP") == nullptr) {
		std::remove(options.out.c_str());
	}
}

// BOUNCE303.XML (beside this file): BOUNCEFM18P.XML with the 303 as its engine (hostedEngine="303") and a record
// that is the first preset with the slide time at its longest (pot 127, 360 ms), so a slide cannot be mistaken for
// a jump. Its clip, at 100 BPM (275.625 frames a tick), is what a 303 line is made of in a Deluge clip:
// - A2 from tick 0 for 480, and A3 from tick 384 for 288: the first is still held when the second starts, so the
//   Sound gives the engine an overlap, which is the 303's slide;
// - A2 at tick 768 with velocity 80 and at tick 1152 with velocity 127: the second is accented (100 and up);
// - A3 at tick 1536, after a rest: no overlap, so the pitch jumps.
// This goes through the clip, the arpeggiator (off) and Sound::noteOnPostArpeggiator, not through hosted::Engine.
TEST(Bounce, A303TrackSlidesOnOverlappingNotesAndAccentsOnVelocity) {
	bounce::Options options;
	options.card = card;
	options.songFile = sourceDir() + "/BOUNCE303.XML";
	options.out = tempPath("303.wav");
	auto const result = bounce::run(options);
	CHECK_TEXT(result.ok, result.error.c_str());
	Wav const wav = readWav(options.out);
	checkIsTheFormat(wav);
	UNSIGNED_LONGLONGS_EQUAL(8 * kOneBarFrames, wav.frames);
	CHECK_TEXT(wav.peak > kSilent, "the 303 track is silent");
	auto const heard = samplesOf(options.out);
	// The pitch over `length` frames from `from`: the first strong peak of the autocorrelation.
	auto const pitch = [&](size_t from, size_t length) {
		std::vector<double> r(601, 0.0);
		double top = 0;
		for (size_t lag = 100; lag <= 600; lag++) {
			for (size_t i = from; i < from + length; i++) {
				r[lag] += heard.left[i] * heard.left[i + lag];
			}
			top = std::max(top, r[lag]);
		}
		for (size_t lag = 101; lag < 600; lag++) {
			if (r[lag] > 0.9 * top && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1]) {
				return 44100.0 / lag;
			}
		}
		return 0.0;
	};
	auto const level = [&](size_t from, size_t length) {
		double sum = 0;
		for (size_t i = from; i < from + length; i++) {
			sum += heard.left[i] * heard.left[i];
		}
		return std::sqrt(sum / length);
	};
	auto const tick = [](double ticks) { return (size_t)(ticks * 275.625); };
	// the slide: A2 before it, between the two 30 to 75 ms in (the standalone voice is at 167 Hz there), A3 a second on
	DOUBLES_EQUAL(110.0, pitch(tick(384) - 4410, 1764), 1.5);
	double const sliding = pitch(tick(384) + 1323, 1984);
	CHECK_TEXT(sliding > 125 && sliding < 200, ("the overlap did not slide: Hz " + std::to_string(sliding)).c_str());
	DOUBLES_EQUAL(220.0, pitch(tick(384) + 44100, 1764), 3.0);
	// after a rest, no slide: A3 from the note's start
	DOUBLES_EQUAL(220.0, pitch(tick(1536) + 1323, 1984), 3.0);
	// the accent: velocity 127 is louder than velocity 80 (2.6 times in the standalone voice)
	double const plain = level(tick(768), 1764);
	double const accented = level(tick(1152), 1764);
	CHECK_TEXT(plain > 0.0005, "the plain note is silent");
	CHECK_TEXT(accented > 1.5 * plain, "velocity 127 was not accented");
	std::remove(options.out.c_str());
}

// BOUNCEMINI.XML (beside this file): BOUNCE303.XML with MINI as its engine (hostedEngine="mini") and a record that is
// one saw at 8' through the open filter, the loudness contour an organ's (no decay, the release at once) and the
// glide at 99 ms. Its clip, at 100 BPM:
// - A2 from tick 0 for 480, and A3 from tick 384 for 288: the first is still held when the second starts, so the
//   pitch glides up over the glide time;
// - A2 at tick 768 for 200, then a rest: the note stops at once, since decay is the release and its switch is off;
// - A3 at tick 1536, after the rest: it glides there too, from the A2 before, as the original's glide does.
// This goes through the clip and Sound::noteOnPostArpeggiator, not through hosted::Engine.
TEST(Bounce, AMiniTrackGlidesBetweenNotesAndStopsWhenReleased) {
	bounce::Options options;
	options.card = card;
	options.songFile = sourceDir() + "/BOUNCEMINI.XML";
	options.out = tempPath("mini.wav");
	auto const result = bounce::run(options);
	CHECK_TEXT(result.ok, result.error.c_str());
	Wav const wav = readWav(options.out);
	checkIsTheFormat(wav);
	UNSIGNED_LONGLONGS_EQUAL(8 * kOneBarFrames, wav.frames);
	CHECK_TEXT(wav.peak > kSilent, "the MINI track is silent");
	auto const heard = samplesOf(options.out);
	// The pitch over `length` frames from `from`: the first strong peak of the autocorrelation.
	auto const pitch = [&](size_t from, size_t length) {
		std::vector<double> r(601, 0.0);
		double top = 0;
		for (size_t lag = 100; lag <= 600; lag++) {
			for (size_t i = from; i < from + length; i++) {
				r[lag] += heard.left[i] * heard.left[i + lag];
			}
			top = std::max(top, r[lag]);
		}
		for (size_t lag = 101; lag < 600; lag++) {
			if (r[lag] > 0.9 * top && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1]) {
				return 44100.0 / lag;
			}
		}
		return 0.0;
	};
	auto const level = [&](size_t from, size_t length) {
		double sum = 0;
		for (size_t i = from; i < from + length; i++) {
			sum += heard.left[i] * heard.left[i];
		}
		return std::sqrt(sum / length);
	};
	auto const tick = [](double ticks) { return (size_t)(ticks * 275.625); };
	// the glide: A2 before it, between the two 20 to 50 ms in, A3 a second on
	DOUBLES_EQUAL(110.0, pitch(tick(384) - 4410, 1764), 1.5);
	double const gliding = pitch(tick(384) + 882, 1323);
	CHECK_TEXT(gliding > 125 && gliding < 210, ("the pitch did not glide: Hz " + std::to_string(gliding)).c_str());
	DOUBLES_EQUAL(220.0, pitch(tick(384) + 44100, 1764), 3.0);
	// released with the decay switch off: sounding while held, silent a quarter of a second after the key
	double const held = level(tick(768) + 4410, 1764);
	CHECK_TEXT(held > 0.0005, "the held note is silent");
	CHECK_TEXT(level(tick(968) + 11025, 1764) < 0.001 * held, "the released note rings on");
	// after the rest it glides again, from the A2 before, and arrives
	double const again = pitch(tick(1536) + 882, 1323);
	CHECK_TEXT(again > 125 && again < 210, ("no glide after a rest: Hz " + std::to_string(again)).c_str());
	DOUBLES_EQUAL(220.0, pitch(tick(1536) + 22050, 1764), 3.0);
	std::remove(options.out.c_str());
}

TEST(Bounce, ASessionSongIsItsLongestClipsLoopLong) {
	auto const options = sawSong("loop.wav");
	auto const result = bounce::run(options);
	CHECK_TEXT(result.ok, result.error.c_str());
	STRCMP_EQUAL("clip loop", result.lengthRule.c_str());
	Wav const wav = readWav(options.out);
	checkIsTheFormat(wav);
	UNSIGNED_LONGLONGS_EQUAL(kOneBarFrames, wav.frames);
	CHECK_TEXT(wav.peak > kSilent, "the bounce is silent");
	std::remove(options.out.c_str());
}

// The high note plays the second round of two: a single round would be without it. A clip that is off lasts as long as its loop.
TEST(Bounce, ASessionSongLastsUntilItsNotesOfEverySoManyRoundsHavePlayed) {
	auto const framesOf = [](std::string const& song) {
		auto options = sawSong("rounds.wav");
		std::string const file = options.out + ".XML";
		std::ofstream(file, std::ios::binary) << song;
		options.songFile = file;
		auto const result = bounce::run(options);
		std::remove(file.c_str());
		CHECK_TEXT(result.ok, result.error.c_str());
		STRCMP_EQUAL("clip loop", result.lengthRule.c_str());
		Wav const wav = readWav(options.out);
		std::remove(options.out.c_str());
		return wav.frames;
	};
	std::string const second = "<noteRow y=\"81\" noteDataWithSplitProb=\"0x0000006000000018644014020200\" />\n";
	std::string song = sampled_song::SongFile(120).synth("type=\"sine\"", "", sampled_song::SongFile::row(69, {{0, 24}}) + second).text();
	UNSIGNED_LONGLONGS_EQUAL(2 * 88200, framesOf(song));
	song.replace(song.find("isPlaying=\"1\""), 13, "isPlaying=\"0\"");
	UNSIGNED_LONGLONGS_EQUAL(88200, framesOf(song));
}

// BOUNCESAW.XML without its clips' <soundParams>, as an old or a hand-made song can be. The engine fills them in only for
// a file from before V2.0; for any other it froze, without engine patch 0024, with E412 as the song loaded
// (Song::setupPatchingForAllParamManagers). With synthDefaultsVolume, each synth has the first clip's params as its own
// <defaultParams>, at that volume. Gives the path of the song it writes.
std::string songWithoutClipParams(char const* name, char const* synthDefaultsVolume = nullptr) {
	std::ifstream in(sourceDir() + "/BOUNCESAW.XML", std::ios::binary);
	std::string song((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	std::string const open = "<soundParams", close = "</soundParams>";
	std::string defaults;
	for (size_t from; (from = song.find(open)) != std::string::npos;) {
		size_t const end = song.find(close, from);
		CHECK(end != std::string::npos);
		if (defaults.empty()) {
			defaults = song.substr(from + open.size(), end - from - open.size());
		}
		song.erase(from, end + close.size() - from);
	}
	CHECK(!defaults.empty());
	if (synthDefaultsVolume != nullptr) {
		std::string const volume = "\tvolume=\"";
		size_t const at = defaults.find(volume);
		CHECK(at != std::string::npos);
		defaults.replace(at + volume.size(), 10, synthDefaultsVolume); // 0x and 8 digits
		defaults = "<defaultParams" + defaults + "</defaultParams>";
		int synths = 0;
		for (size_t at = 0; (at = song.find("</sound>", at)) != std::string::npos; synths++) {
			song.insert(at, defaults);
			at += defaults.size() + 1;
		}
		LONGS_EQUAL(2, synths);
	}
	std::string const path = tempPath(name);
	std::ofstream(path, std::ios::binary) << song;
	return path;
}

int32_t peakOfSong(std::string const& song) {
	bounce::Options options;
	options.card = card;
	options.songFile = song;
	options.out = song + ".wav";
	auto const result = bounce::run(options);
	std::remove(song.c_str());
	CHECK_TEXT(result.ok, result.error.c_str());
	int32_t const peak = readWav(options.out).peak;
	std::remove(options.out.c_str());
	return peak;
}

TEST(Bounce, AClipWithoutParamsLoadsAndPlaysAPlainSynth) {
	CHECK_TEXT(peakOfSong(songWithoutClipParams("no-params.XML")) > kSilent, "the song is silent");
}

// The synth's own params, not plain ones: heard at its volume, and silent when that is off.
TEST(Bounce, AClipWithoutParamsTakesItsSynthsOwn) {
	CHECK_TEXT(peakOfSong(songWithoutClipParams("synth-params.XML", "0x4CCCCCA8")) > kSilent, "the song is silent");
	CHECK_TEXT(peakOfSong(songWithoutClipParams("synth-quiet.XML", "0x80000000")) <= kSilent,
	           "the clip didn't take its synth's volume");
}

// BOUNCEARR.XML (beside this file): BOUNCESAW.XML with an arrangement on its first synth: clipInstances "0x" then 24
// hex digits an instance (position, length, clip index, 8 digits each, as Output writes them): 00000180 00000180
// 00000000, the first clip at tick 384 (0x180, the second bar), 384 ticks long. So the arrangement ends at tick 768:
// two bars, 2 * 105,840 = 211,680 frames, the first silent (nothing in the arrangement there), the second not.
TEST(Bounce, AnArrangementIsBouncedToItsEnd) {
	auto options = sawSong("arrangement.wav");
	options.songFile = sourceDir() + "/BOUNCEARR.XML";
	auto const result = bounce::run(options);
	CHECK_TEXT(result.ok, result.error.c_str());
	STRCMP_EQUAL("arrangement end", result.lengthRule.c_str());
	UNSIGNED_LONGLONGS_EQUAL(211680, readWav(options.out).frames);
	CHECK_TEXT(readWav(options.out, kOneBarFrames).peak > kSilent, "the arrangement's clip, in the second bar, is silent");
	CHECK_TEXT(readWav(options.out, 0, kOneBarFrames).peak < kSilent,
	           "the first bar, where the arrangement has nothing, isn't silent: played as the session?");
	std::remove(options.out.c_str());
}

// The arranger's loop (upstream's community feature, which the card's settings may have on) is for playing: a bounce goes through to
// the end, as the firmware's own stem export does. Here the loop is the silent first bar.
TEST(Bounce, TheArrangersLoopIsNotInTheBounce) {
	std::ifstream in(sourceDir() + "/BOUNCEARR.XML", std::ios::binary);
	std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	std::string const layout = "sessionLayout=\"0\"";
	size_t const at = text.find(layout);
	CHECK(at != std::string::npos);
	text.insert(at + layout.size(), " arrangerLoopStart=\"0\" arrangerLoopEnd=\"384\"");
	std::string const file = tempPath("loop.XML");
	std::ofstream(file, std::ios::binary) << text;
	auto options = sawSong("loop.wav");
	options.songFile = file;
	CHECK(bounce::run(options).ok); // The first bounce of a run starts the firmware, which reads the card's settings
	auto const was = runtimeFeatureSettings.get(RuntimeFeatureSettingType::EnableArrangerLoop);
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::EnableArrangerLoop, RuntimeFeatureStateToggle::On);
	auto const result = bounce::run(options);
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::EnableArrangerLoop, was);
	std::remove(file.c_str());
	CHECK_TEXT(result.ok, result.error.c_str());
	int32_t const secondBar = readWav(options.out, kOneBarFrames).peak;
	std::remove(options.out.c_str());
	CHECK_TEXT(secondBar > kSilent, "the loop, a silent bar, played again in place of the second bar");
}

// A song of samples, bounced: a synth looping a 1.2 kHz sine on the right of a stereo file, and a 3 s audio clip of
// 441 Hz on the left, stretched to a bar of 4 s. The render is far faster than real time, and waits for every read:
// each is there from the first beat to the last, with no gap. The files go into the snapshot, once a first bounce has
// made it.
TEST(Bounce, ASongsSamplesPlayWithoutAGap) {
	auto options = sawSong("samples.wav");
	options.bars = 0.25;
	CHECK(bounce::run(options).ok);
	auto const side = [](double hz, int on) {
		return [hz, on](double t, int channel) { return channel == on ? 0.4 * std::sin(2 * M_PI * hz * t) : 0.0; };
	};
	f_mkdir("SAMPLES");
	auto const clip = sampled_song::wavFile(3, side(441, 0), {.rate = 22050, .channels = 2});
	sampled_song::writeCardFile("SAMPLES/CLIP.WAV", clip.data(), clip.size());
	auto const loop = sampled_song::wavFile(1, side(1200, 1), {.rate = 22050, .channels = 2});
	sampled_song::writeCardFile("SAMPLES/LOOP.WAV", loop.data(), loop.size());
	std::string const song =
	    sampled_song::SongFile(60)
	        .audioClip("SAMPLES/CLIP.WAV", 0, 3 * 22050, 384, "pitchSpeedIndependent=\"1\"")
	        .synth("type=\"sample\" loopMode=\"2\" fileName=\"SAMPLES/LOOP.WAV\"",
	               "<zone startSamplePos=\"0\" endSamplePos=\"22050\" />\n", sampled_song::SongFile::row(60, {{0, 768}}), 768)
	        .text();
	sampled_song::writeCardFile("SONGS/SAMPLED.XML", song.data(), song.size());

	options = {.card = card, .song = "SONGS/SAMPLED.XML", .out = tempPath("samples.wav")};
	auto const result = bounce::run(options);
	CHECK_TEXT(result.ok, result.error.c_str());
	auto heard = samplesOf(options.out);
	UNSIGNED_LONGLONGS_EQUAL(8 * 44100, heard.left.size()); // the synth's clip: two bars at 60 BPM
	for (double const bar : {0.0, 4.0}) {
		SOUNDS_AS(441, heard, bar + 0.1, bar + 3.9);
	}
	std::swap(heard.left, heard.right);
	SOUNDS_AS(1200, heard, 0.1, 7.9);
	std::remove(options.out.c_str());
}

// Where notes are heard, with renders of either length (engine patch 0025). A song tick cuts the render before it short, so
// a note starts exactly at its place, and with notes sounding at once (engine patch 0018, the default) is heard there
// whatever the length. Upstream's way, DELUQ_NOTES_AT_ONCE=0, leaves a voice out of the render its note starts in: heard
// one render late, so how late does depend on the length. 97 BPM: ticks fall anywhere in a render.
TEST(Bounce, NotesAreHeardAtTheirPlaceWhateverTheRendersLength) {
	auto first = sawSong("places-first.wav");
	first.bars = 0.25;
	CHECK(bounce::run(first).ok); // the snapshot is made, so the song can be put in it
	std::remove(first.out.c_str());
	std::vector<std::pair<int, int>> notes;
	for (int n = 0; n < 24; n++) {
		notes.emplace_back(n * 48 + 7 * (n % 5), 12);
	}
	std::string const song =
	    sampled_song::SongFile(97)
	        .synth("type=\"square\" transpose=\"0\" cents=\"0\" retrigPhase=\"0\"", "", sampled_song::SongFile::row(60, notes), 1152)
	        .text();
	sampled_song::writeCardFile("SONGS/PLACES.XML", song.data(), song.size());
	struct Settings {
		uint32_t const codecPeriod = AudioEngine::codecPeriod;
		~Settings() {
			AudioEngine::codecPeriod = codecPeriod;
			unsetenv("DELUQ_NOTES_AT_ONCE");
		}
	} const asTheyWere;
	auto const heardAt = [&](uint32_t codecPeriod, char const* atOnce) {
		AudioEngine::codecPeriod = codecPeriod;
		setenv("DELUQ_NOTES_AT_ONCE", atOnce, 1);
		bounce::Options const options{.card = card, .song = "SONGS/PLACES.XML", .out = tempPath("places.wav")};
		auto const result = bounce::run(options);
		CHECK_TEXT(result.ok, result.error.c_str());
		auto const left = samplesOf(options.out).left;
		std::remove(options.out.c_str());
		std::vector<int> starts;
		for (int i = 0, silent = 1000; i < int(left.size()); i++) {
			bool const sounds = std::abs(left[i]) > 1e-5;
			if (sounds && silent >= 1000) {
				starts.push_back(i);
			}
			silent = sounds ? 0 : silent + 1;
		}
		CHECK_EQUAL(notes.size(), starts.size());
		return starts;
	};
	auto const upstreams = heardAt(0, "1");
	auto const whole = heardAt(32, "1");
	auto const upstreamsLate = heardAt(0, "0");
	auto const wholeLate = heardAt(32, "0");
	int apart = 0;
	for (size_t n = 0; n < notes.size(); n++) {
		CHECK_EQUAL(upstreams[n], whole[n]);
		DOUBLES_EQUAL(notes[n].first * (44100 * 60 / (97 * 96.)), whole[n], 2);
		for (int const late : {upstreamsLate[n] - upstreams[n], wholeLate[n] - whole[n]}) {
			CHECK(late > 0 && late <= 128); // a render
		}
		apart = std::max(apart, std::abs(upstreamsLate[n] - wholeLate[n]));
	}
	CHECK(apart > 0);
}

TEST(Bounce, BarsGivenAreThatManyBars) {
	auto options = sawSong("bars.wav");
	options.bars = 3;
	auto const result = bounce::run(options);
	CHECK_TEXT(result.ok, result.error.c_str());
	STRCMP_EQUAL("bars given", result.lengthRule.c_str());
	UNSIGNED_LONGLONGS_EQUAL(3 * kOneBarFrames, readWav(options.out).frames);
	std::remove(options.out.c_str());
}

TEST(Bounce, TheTailComesAfterTheSongsEnd) {
	auto options = sawSong("tail.wav");
	options.tailSeconds = 0.5;
	auto const result = bounce::run(options);
	CHECK_TEXT(result.ok, result.error.c_str());
	UNSIGNED_LONGLONGS_EQUAL(kOneBarFrames, result.songFrames);
	UNSIGNED_LONGLONGS_EQUAL(kOneBarFrames + 22050, readWav(options.out).frames);
	std::remove(options.out.c_str());
}

// HAZE is part of what a song is, so of its bounce (deluge/hosted/haze): its echoes are in the tail, where the song itself is
// silent.
TEST(Bounce, HazeIsInTheBounce) {
	std::ifstream in(sourceDir() + "/BOUNCESAW.XML", std::ios::binary);
	std::string const plain((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	std::string const file = tempPath("haze.XML");
	int32_t peaks[2] = {};
	for (int with = 0; with < 2; with++) {
		std::string text = plain;
		if (with != 0) {
			text.insert(text.rfind("</song>"), "<deluqHaze mode=\"1\" position1=\"8\" feedback1=\"90\" />\n<deluqHazeSends>\n"
			                                   "<send track=\"0\" amount=\"128\" />\n<send track=\"1\" amount=\"128\" />\n"
			                                   "</deluqHazeSends>\n");
		}
		std::ofstream(file, std::ios::binary) << text;
		auto options = sawSong("haze.wav");
		options.songFile = file;
		options.tailSeconds = 4;
		auto const result = bounce::run(options);
		CHECK_TEXT(result.ok, result.error.c_str());
		peaks[with] = readWav(options.out, kOneBarFrames + 3 * 44100).peak;
		std::remove(options.out.c_str());
	}
	std::remove(file.c_str());
	CHECK(peaks[0] < kSilent);
	CHECK(peaks[1] > 4 * kSilent);
}

// The card's own song, from the card (no song file): ARM only (Supersaw::render, above).
TEST(Bounce, TheCardsHeadlessSongIsOneBarAndNotSilent) {
#if defined(__arm__)
	bounce::Options options;
	options.card = card;
	options.song = "SONGS/HEADLESS.XML";
	options.out = tempPath("headless.wav");
	auto const result = bounce::run(options);
	CHECK_TEXT(result.ok, result.error.c_str());
	Wav const wav = readWav(options.out);
	checkIsTheFormat(wav);
	UNSIGNED_LONGLONGS_EQUAL(kOneBarFrames, wav.frames);
	CHECK_TEXT(wav.peak > kSilent, "the bounce is silent");
	std::remove(options.out.c_str());
#endif
}

// Faster than real time: four bars (9.6 s of song) take less than 9.6 s to render.
TEST(Bounce, RendersFasterThanRealTime) {
	auto options = sawSong("fast.wav");
	options.bars = 4;
	auto const started = std::chrono::steady_clock::now();
	auto const result = bounce::run(options);
	double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
	CHECK_TEXT(result.ok, result.error.c_str());
	std::printf("\n4 bars (%.1f s of song) bounced in %.2f s (render %.2f s)\n", 4 * kOneBarSeconds, took,
	            result.wallSeconds);
	CHECK(took < 4 * kOneBarSeconds);
	std::remove(options.out.c_str());
}

// Absurd lengths are refused before anything renders, and leave no file.
TEST(Bounce, AbsurdBarsOrTailAreRefused) {
	for (auto const& [bars, tail] : {std::pair{1e9, 0.0}, {10001.0, 0.0}, {-1.0, 0.0}, {0.0, 601.0}, {0.0, 1e300}}) {
		auto options = sawSong("absurd.wav");
		options.bars = bars;
		options.tailSeconds = tail;
		auto const result = bounce::run(options);
		CHECK_FALSE(result.ok);
		CHECK(!result.error.empty());
		CHECK(access(options.out.c_str(), F_OK) != 0);
	}
	STRCMP_EQUAL("", bounce::badNumbers({.bars = 10000, .tailSeconds = 600}).c_str());
}

// The WAV replaces the older one only when finished, with no hidden .part left.
TEST(Bounce, AFinishedBounceReplacesTheOlderWav) {
	auto const options = sawSong("part.wav");
	putOlderWav(options.out);
	auto const result = bounce::run(options);
	CHECK_TEXT(result.ok, result.error.c_str());
	CHECK(access(partOf(options.out).c_str(), F_OK) != 0);
	Wav const wav = readWav(options.out);
	checkIsTheFormat(wav);
	UNSIGNED_LONGLONGS_EQUAL(kOneBarFrames, wav.frames);
	std::remove(options.out.c_str());
}

TEST(Bounce, AFailedBounceLeavesTheOlderWavAndNoPart) {
	auto options = sawSong("failed.wav");
	options.bars = 0.25; // shorter than a checkpoint, so sync fails when finishing
	auto const older = putOlderWav(options.out);
	using Failure = FailingOutput::Failure;
	for (auto const failure : {Failure::samples, Failure::sync, Failure::rename}) {
		FailingOutput disk(failure);
		options.files = &disk;
		auto const result = bounce::run(options);
		CHECK(disk.failed);
		CHECK_FALSE(result.ok);
		CHECK(!result.error.empty());
		CHECK(access(partOf(options.out).c_str(), F_OK) != 0);
		std::ifstream in(options.out, std::ios::binary);
		std::vector<uint8_t> const bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		CHECK(older == bytes);
	}
	std::remove(options.out.c_str());
}

TEST(Bounce, AMissingSongIsAnErrorAndWritesNothing) {
	bounce::Options options;
	options.card = card;
	options.song = "SONGS/NOSUCH.XML";
	options.out = tempPath("missing.wav");
	auto const result = bounce::run(options);
	CHECK_FALSE(result.ok);
	CHECK(!result.error.empty());
	CHECK(access(options.out.c_str(), F_OK) != 0);
}

// It was bounced as far as it went, and so would the blank song be that is there once it is refused.
TEST(Bounce, ASongCutOffIsAnErrorAndWritesNothing) {
	auto options = sawSong("cut.wav");
	std::ifstream in(options.songFile, std::ios::binary);
	std::string const whole((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	options.songFile = tempPath("cut.XML");
	std::ofstream(options.songFile, std::ios::binary) << whole.substr(0, whole.size() / 2);
	auto const result = bounce::run(options);
	std::remove(options.songFile.c_str());
	CHECK_FALSE(result.ok);
	CHECK(result.error.find("cut off") != std::string::npos);
	CHECK(access(options.out.c_str(), F_OK) != 0);
}

int main(int argc, char** argv) {
	host_stop::install();
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	char const* headlessCard = std::getenv("HEADLESS_CARD");
	if (headlessCard == nullptr) {
		std::fputs("BounceTests: HEADLESS_CARD names no card image (pc-suites.sh makes one)\n", stderr);
		return 2;
	}
	card = tempPath("card.img");
	{
		std::ifstream from(headlessCard, std::ios::binary);
		std::ofstream to(card, std::ios::binary);
		to << from.rdbuf();
	}
	chmod(card.c_str(), 0444);
	cardHash = hashOf(card);
	firmware_host::failureHook = [](char const* message) { FAIL(message); };
	int const failed = CommandLineTestRunner::RunAllTests(argc, argv);
	chmod(card.c_str(), 0644);
	std::remove(card.c_str());
	std::fflush(nullptr);
	std::_Exit(failed); // as the other runners on the firmware: its global objects are never destroyed
}
