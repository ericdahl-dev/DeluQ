// Synths that play samples from the card, in a song (sampled_song.h): the right pitch, for the right time, however the
// sample is played. A sample with no note in its file plays as it is at note 60.
#include "sampled_song.h"

using namespace sampled_song;

namespace {
// How a sample plays (SampleRepeatMode): with its note, to its end, looped, or stretched over the note's length.
constexpr char const* kCut = "type=\"sample\" loopMode=\"0\" ";
constexpr char const* kOnce = "type=\"sample\" loopMode=\"1\" ";
constexpr char const* kLoop = "type=\"sample\" loopMode=\"2\" ";
constexpr char const* kStretch = "type=\"sample\" loopMode=\"3\" ";
constexpr char const* kSpeedIndependent = "timeStretchEnable=\"1\" ";

std::string playing(std::string const& path) {
	return "fileName=\"" + path + "\"";
}
std::string zone(int start, int end, std::string const& loop = "") {
	return "<zone startSamplePos=\"" + std::to_string(start) + "\" endSamplePos=\"" + std::to_string(end) + "\" " + loop
	       + "/>\n";
}
/// One note from the start of the song, at 120 BPM: a quarter note, 96 ticks, is half a second.
std::string note(int pitch, int ticks) {
	return SongFile::row(pitch, {{0, ticks}});
}
/// A song of one synth, playing this path's sample from start to end.
SongFile synthSong(char const* how, std::string const& path, std::string const& zoneTag, std::string const& notes) {
	return SongFile(120).synth(how + playing(path), zoneTag, notes);
}
std::string aSecondOf441() {
	return putWav("SINE441", 1, sine(441));
}
} // namespace

TEST_GROUP(SampledSynth){};

TEST(SampledSynth, ASamplePlaysAtItsOwnPitchUntilItsNoteEnds) {
	if (noRealCard()) {
		return;
	}
	loadSong(synthSong(kCut, aSecondOf441(), zone(0, 44100), note(60, 96)));
	Playing song;
	song.render(1);
	SOUNDS_AS(441, song.heard, 0.02, 0.48);
	IS_SILENT(song.heard, 0.55, 1);
}

TEST(SampledSynth, AnOctaveUpItPlaysTwiceAsFastAndAnOctaveDownHalf) {
	if (noRealCard()) {
		return;
	}
	auto const path = aSecondOf441();
	{
		loadSong(synthSong(kCut, path, zone(0, 44100), note(72, 288)));
		Playing song;
		song.render(1);
		SOUNDS_AS(882, song.heard, 0.02, 0.48);
		IS_SILENT(song.heard, 0.55, 1); // over, though its note is held for 1.5 s
	}
	loadSong(synthSong(kCut, path, zone(0, 44100), note(48, 384)));
	Playing song;
	song.render(1.9);
	SOUNDS_AS(220.5, song.heard, 0.02, 1.9);
}

TEST(SampledSynth, AOneShotPlaysToItsEndHoweverShortItsNote) {
	if (noRealCard()) {
		return;
	}
	loadSong(synthSong(kOnce, aSecondOf441(), zone(0, 44100), note(60, 12)));
	Playing song;
	song.render(1.5);
	SOUNDS_AS(441, song.heard, 0.02, 0.98);
	IS_SILENT(song.heard, 1.05, 1.5);
}

// The loop's 0.2 s (4410 to 13230) hold a whole number of the sine's cycles (88.2 is not one: the seam is crossfaded),
// and the note lasts 1.5 s, longer than the sample.
TEST(SampledSynth, ALoopedSampleSoundsAsLongAsItsNote) {
	if (noRealCard()) {
		return;
	}
	auto const path = putWav("SINE500", 1, sine(500));
	loadSong(synthSong(kLoop, path, zone(0, 44100, "startLoopPos=\"4410\" endLoopPos=\"13230\" "), note(60, 288)));
	Playing song;
	song.render(1.9);
	SOUNDS_AS(500, song.heard, 0.02, 1.48);
	IS_SILENT(song.heard, 1.55, 1.9);
}

// A loop of this many samples of a sine it doesn't hold a whole number of cycles of, so its seam needs the crossfade,
// under a note of 1.5 s.
static std::vector<double> loopOf(int samples, int crossfadeMs, int pitch = 60) {
	auto const path = putWav("SINE217", 1, sine(217.3));
	std::string const how = kLoop + ("loopCrossfadeMs=\"" + std::to_string(crossfadeMs) + "\" ");
	std::string const loop = "startLoopPos=\"5304\" endLoopPos=\"" + std::to_string(5304 + samples) + "\" ";
	loadSong(synthSong(how.c_str(), path, zone(0, 44100, loop), note(pitch, 288)));
	Playing song;
	song.render(1.4);
	return song.heard.left;
}

// A crossfade longer than half its loop is as one of half the loop: 100 ms on a loop of 40 or 80 ms, 20 or 40 ms.
// (Upstream has none there since d064a9f: DeluQ patch 0016.)
TEST(SampledSynth, ALoopTooShortForItsCrossfadeGetsAShorterOne) {
	if (noRealCard()) {
		return;
	}
	for (int const pitch : {55, 60, 72}) {
		for (int const ms : {20, 40}) {
			int const samples = 2 * ms * 441 / 10;
			CHECK(loopOf(samples, 100, pitch) == loopOf(samples, ms, pitch));
			CHECK(loopOf(samples, 100, pitch) != loopOf(samples, 0, pitch));
		}
	}
}

// Under 256 samples half the loop is less than the 128 the engine renders at once, and it would step over some passes'
// crossfades and not others': a screech. Such a loop has none at all.
TEST(SampledSynth, ATinyLoopHasNoCrossfadeAtAll) {
	if (noRealCard()) {
		return;
	}
	for (int const samples : {15, 100, 255}) {
		CHECK(loopOf(samples, 100) == loopOf(samples, 0));
	}
	CHECK(loopOf(256, 100) != loopOf(256, 0));
}

// Up from 300 to 900 Hz, the pitch at t is 300 + 600 t: reversed, it comes down.
TEST(SampledSynth, AReversedSamplePlaysFromItsEndToItsStart) {
	if (noRealCard()) {
		return;
	}
	auto const path =
	    putWav("SWEEP", 1, [](double t, int) { return 0.5 * std::sin(2 * M_PI * (300 * t + 300 * t * t)); });
	loadSong(synthSong(kCut, "\" reversed=\"1\" fileName=\"" + path, zone(0, 44100), note(60, 192)));
	Playing song;
	song.render(1.3);
	DOUBLES_EQUAL(840, song.heard.hz(0.05, 0.15), 10);
	DOUBLES_EQUAL(600, song.heard.hz(0.45, 0.55), 10);
	DOUBLES_EQUAL(360, song.heard.hz(0.85, 0.95), 10);
	IS_SILENT(song.heard, 1.05, 1.3);
}

// Two samples over the keyboard: 220 Hz (its own pitch at note 57) up to note 60, 880 Hz (at 81) above.
TEST(SampledSynth, EachNotePlaysTheSampleOfItsRangeInTune) {
	if (noRealCard()) {
		return;
	}
	auto const range = [](std::string const& path, std::string const& top, int transpose) {
		return "<sampleRange " + top + playing(path) + " transpose=\"" + std::to_string(transpose)
		       + "\" cents=\"0\">\n" + zone(0, 44100) + "</sampleRange>\n";
	};
	std::string const ranges = "<sampleRanges>\n" + range(putWav("LOW220", 1, sine(220)), "rangeTopNote=\"60\" ", 3)
	                           + range(putWav("HIGH880", 1, sine(880)), "", -21) + "</sampleRanges>\n";
	std::string const notes = SongFile::row(57, {{0, 96}}) + SongFile::row(60, {{96, 96}}) + SongFile::row(69, {{192, 96}});
	loadSong(SongFile(120).synth(kCut, ranges, notes));
	saveAndLoadAgain(); // as they were loaded, so they are saved
	Playing song;
	song.render(1.5);
	SOUNDS_AS(220, song.heard, 0.02, 0.48);
	SOUNDS_AS(261.63, song.heard, 0.52, 0.98);
	SOUNDS_AS(440, song.heard, 1.02, 1.48);
}

// Files at other sample rates, of 24 bits, and in stereo (each side its own pitch), up to 96 kHz.
TEST(SampledSynth, FilesOfOtherRatesAndFormatsPlayAtTheirPitchForTheirLength) {
	if (noRealCard()) {
		return;
	}
	for (SampleFormat const format : {SampleFormat{8000, 16, 2}, {22050, 24, 2}, {48000, 16, 2}, {96000, 24, 2}}) {
		auto const path = putWav("R" + std::to_string(format.rate) + "B" + std::to_string(format.bits), 0.5,
		                         [](double t, int channel) { return 0.5 * std::sin(2 * M_PI * (channel ? 660 : 441) * t); }, format);
		loadSong(synthSong(kCut, path, zone(0, format.rate / 2), note(60, 288)));
		Playing song;
		song.render(0.8);
		SOUNDS_AS(441, song.heard, 0.02, 0.48);
		IS_SILENT(song.heard, 0.55, 0.8);
		std::swap(song.heard.left, song.heard.right);
		SOUNDS_AS(format.channels == 2 ? 660 : 441, song.heard, 0.02, 0.48);
	}
}

// Pitch and speed independent (time-stretch): an octave up or down, the sample still lasts its own second.
TEST(SampledSynth, WithSpeedIndependentOfPitchEveryNoteLastsAsLong) {
	if (noRealCard()) {
		return;
	}
	auto const path = aSecondOf441();
	for (auto const& [pitch, hz] : {std::pair{72, 882.0}, {48, 220.5}}) {
		loadSong(synthSong((std::string(kCut) + kSpeedIndependent).c_str(), path, zone(0, 44100), note(pitch, 384)));
		Playing song;
		song.render(1.5);
		SOUNDS_AS(hz, song.heard, 0.05, 0.9);
		IS_SILENT(song.heard, 1.2, 1.5);
	}
}

// STRETCH fits the sample's second to its note's 1.5 s: by its speed alone with speed independent, else with its pitch.
TEST(SampledSynth, AStretchedSampleLastsAsLongAsItsNote) {
	if (noRealCard()) {
		return;
	}
	auto const path = aSecondOf441();
	for (auto const& [how, hz] : {std::pair{std::string(kStretch) + kSpeedIndependent, 441.0}, {kStretch, 294.0}}) {
		loadSong(synthSong(how.c_str(), path, zone(0, 44100), note(60, 288)));
		Playing song;
		song.render(1.8);
		SOUNDS_AS(hz, song.heard, 0.05, 1.4);
		IS_SILENT(song.heard, 1.55, 1.8);
	}
}

// With every byte the allocator has taken, a note's sample can't be read past what is held of it: the engine plays on,
// and once memory is free again so does the sample.
TEST(SampledSynth, WithNoMemoryLeftTheEnginePlaysOnAndTheSampleComesBack) {
	if (noRealCard()) {
		return;
	}
	auto const path = putWav("NOMEMORY", 1, sine(441));
	loadSong(synthSong((std::string(kCut) + kSpeedIndependent).c_str(), path, zone(0, 44100), note(64, 192)));
	{
		Blocks blocks;
		takeAllMemory(blocks);
		Playing song;
		song.render(2);
	}
	Playing song;
	song.render(1);
	SOUNDS_AS(441 * std::pow(2.0, 4 / 12.0), song.heard, 0.05, 0.9);
}

// A synth that plays the input, pitched by its note (the live pitch shifter, whose code is the Deluge's NEON: ARM
// only, elsewhere a stand-in that ends the engine). DeluQ has no input yet, so what it hears is silence; here the
// input's ring holds a sine of 20 cycles, about 431 Hz.
TEST(SampledSynth, TheInputPlaysPitchedByItsNote) {
#if defined(__arm__)
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	int32_t* const input = getRxBufferStart();
	double const hz = 20 * kRate / SSI_RX_BUFFER_NUM_SAMPLES;
	for (int i = 0; i < SSI_RX_BUFFER_NUM_SAMPLES; i++) {
		input[2 * i] = static_cast<int32_t>(0x10000000 * std::sin(2 * M_PI * 20 * i / SSI_RX_BUFFER_NUM_SAMPLES));
	}
	for (int const pitch : {60, 72, 55}) {
		loadSong(SongFile(120).synth("type=\"inLeft\"", "", note(pitch, 288)));
		Playing song;
		song.render(1.4);
		SOUNDS_AS(hz * std::pow(2.0, (pitch - 60) / 12.0), song.heard, 0.1, 1.4);
	}
	std::fill(input, input + SSI_RX_BUFFER_NUM_SAMPLES * NUM_MONO_INPUT_CHANNELS, 0);
#endif
}
